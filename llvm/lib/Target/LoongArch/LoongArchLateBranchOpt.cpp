//===---- LoongArchLateBranchOpt.cpp - Late Stage Branch Optimization -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// This file provides LoongArch specific target optimizations, currently it's
/// limited to convert conditional branches into unconditional branches when
/// the condition can be statically evaluated.
///
//===----------------------------------------------------------------------===//

#include "LoongArchInstrInfo.h"
#include "LoongArchSubtarget.h"

using namespace llvm;

#define LOONGARCH_LATE_BRANCH_OPT_NAME "LoongArch Late Branch Optimisation Pass"

namespace {

struct LoongArchLateBranchOpt : public MachineFunctionPass {
  static char ID;

  LoongArchLateBranchOpt() : MachineFunctionPass(ID) {}

  StringRef getPassName() const override {
    return LOONGARCH_LATE_BRANCH_OPT_NAME;
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    MachineFunctionPass::getAnalysisUsage(AU);
  }

  bool runOnMachineFunction(MachineFunction &Fn) override;

private:
  bool runOnBasicBlock(MachineBasicBlock &MBB) const;
  bool foldStackAddress(MachineBasicBlock &MBB) const;
  bool valueEscapes(MachineBasicBlock &MBB, Register Reg) const;

  const LoongArchInstrInfo *TII = nullptr;
};

static bool isFoldableStackMemOp(unsigned Opc) {
  switch (Opc) {
  case LoongArch::LD_B:
  case LoongArch::LD_H:
  case LoongArch::LD_W:
  case LoongArch::LD_D:
  case LoongArch::LD_BU:
  case LoongArch::LD_HU:
  case LoongArch::LD_WU:
  case LoongArch::ST_B:
  case LoongArch::ST_H:
  case LoongArch::ST_W:
  case LoongArch::ST_D:
  case LoongArch::FLD_S:
  case LoongArch::FLD_D:
  case LoongArch::FST_S:
  case LoongArch::FST_D:
  case LoongArch::VLD:
  case LoongArch::VST:
  case LoongArch::XVLD:
  case LoongArch::XVST:
    return true;
  default:
    return false;
  }
}
} // namespace

char LoongArchLateBranchOpt::ID = 0;
INITIALIZE_PASS(LoongArchLateBranchOpt, "loongarch-late-branch-opt",
                LOONGARCH_LATE_BRANCH_OPT_NAME, false, false)

// Return true if Reg is used on any path leaving MBB before being redefined.
bool LoongArchLateBranchOpt::valueEscapes(MachineBasicBlock &MBB,
                                          Register Reg) const {
  SmallVector<MachineBasicBlock *, 8> Worklist;
  SmallPtrSet<MachineBasicBlock *, 16> Visited;
  for (MachineBasicBlock *Succ : MBB.successors())
    if (Visited.insert(Succ).second)
      Worklist.push_back(Succ);
  while (!Worklist.empty()) {
    MachineBasicBlock *B = Worklist.pop_back_val();
    bool Killed = false;
    for (MachineInstr &MI : *B) {
      if (MI.isDebugInstr())
        continue;
      bool Def = false, Used = false;
      for (const MachineOperand &MO : MI.operands()) {
        if (!MO.isReg() || MO.getReg() != Reg)
          continue;
        if (MO.isDef())
          Def = true;
        else
          Used = true;
      }
      if (Def) {
        Killed = true;
        break;
      }
      if (Used)
        return true;
    }
    if (Killed)
      continue;
    for (MachineBasicBlock *Succ : B->successors())
      if (Visited.insert(Succ).second)
        Worklist.push_back(Succ);
  }
  return false;
}

// Fold a stack address materialization into the memory operations that use it:
//
//   addi.d vreg, $sp, C
//   ld.w   dst, vreg, O
// =>
//   ld.w   dst, $sp, C+O
//
// This is only valid when the address register is neither read before this
// definition (the register may be loop-carried), nor used after the block,
// and every use in between is a memory operation with an immediate offset.
bool LoongArchLateBranchOpt::foldStackAddress(MachineBasicBlock &MBB) const {
  MachineFunction &MF = *MBB.getParent();
  MachineRegisterInfo &MRI = MF.getRegInfo();
  bool Changed = false;

  for (auto I = MBB.begin(), E = MBB.end(); I != E;) {
    MachineInstr &MI = *I++;
    if (MI.getOpcode() != LoongArch::ADDI_D || MI.getNumOperands() < 3)
      continue;
    if (!MI.getOperand(0).isReg() || !MI.getOperand(1).isReg() ||
        !MI.getOperand(2).isImm())
      continue;
    Register Dst = MI.getOperand(0).getReg();
    Register Src = MI.getOperand(1).getReg();
    if (!Dst.isPhysical() || Src != LoongArch::R3 || Dst == LoongArch::R3 ||
        Dst == LoongArch::R22 || Dst == LoongArch::R1 ||
        Dst == LoongArch::R0)
      continue;
    int64_t Imm = MI.getOperand(2).getImm();
    if (!isInt<12>(Imm))
      continue;

    // The address register must not be read before this definition in the
    // block: such a use is loop-carried and would observe a stale value after
    // the definition is removed.
    bool Bail = MBB.isLiveIn(Dst);
    for (auto J = MBB.begin(); !Bail && J != MI.getIterator(); ++J) {
      if (J->isDebugInstr())
        continue;
      for (const MachineOperand &MO : J->operands())
        if (MO.isReg() && MO.getReg() == Dst && MO.isUse()) {
          Bail = true;
          break;
        }
    }
    if (Bail)
      continue;

    // The address must not be observed by debug instructions either.
    for (const MachineOperand &MO : MRI.use_operands(Dst)) {
      if (MO.getParent()->isDebugInstr()) {
        Bail = true;
        break;
      }
    }
    if (Bail)
      continue;

    SmallVector<std::pair<MachineInstr *, int64_t>, 8> Uses;
    for (auto J = std::next(MI.getIterator()); J != E; ++J) {
      MachineInstr &UseMI = *J;
      if (UseMI.isDebugInstr())
        continue;

      for (const MachineOperand &MO : UseMI.operands())
        if (MO.isReg() && MO.isDef() && MO.getReg() == LoongArch::R3) {
          Bail = true;
          break;
        }
      if (Bail)
        break;

      bool Def = false, Used = false;
      for (const MachineOperand &MO : UseMI.operands()) {
        if (!MO.isReg() || MO.getReg() != Dst)
          continue;
        if (MO.isDef())
          Def = true;
        else
          Used = true;
      }
      if (Def)
        break;
      if (!Used)
        continue;
      if (!isFoldableStackMemOp(UseMI.getOpcode()) ||
          UseMI.getNumOperands() < 3 || !UseMI.getOperand(1).isReg() ||
          UseMI.getOperand(1).getReg() != Dst ||
          !UseMI.getOperand(2).isImm() ||
          (UseMI.getOperand(0).isReg() &&
           UseMI.getOperand(0).getReg() == Dst)) {
        Bail = true;
        break;
      }
      int64_t Off = UseMI.getOperand(2).getImm() + Imm;
      if (!isInt<12>(Off)) {
        Bail = true;
        break;
      }
      Uses.push_back({&UseMI, Off});
    }
    if (Bail || Uses.empty() || valueEscapes(MBB, Dst))
      continue;

    for (auto &U : Uses) {
      U.first->getOperand(1).setReg(LoongArch::R3);
      U.first->getOperand(2).setImm(U.second);
    }
    MI.eraseFromParent();
    Changed = true;
  }
  return Changed;
}

bool LoongArchLateBranchOpt::runOnBasicBlock(MachineBasicBlock &MBB) const {
  bool Changed = foldStackAddress(MBB);

  MachineBasicBlock *TBB, *FBB;
  SmallVector<MachineOperand, 4> Cond;
  if (TII->analyzeBranch(MBB, TBB, FBB, Cond, /*AllowModify=*/false))
    return Changed;

  if (!TBB || Cond.size() < 1)
    return Changed;

  // Try and convert a conditional branch that can be evaluated statically
  // into an unconditional branch.
  unsigned Opc = Cond[0].getImm();
  MachineBasicBlock *Folded;
  switch (Opc) {
  case LoongArch::BEQZ:
  case LoongArch::BNEZ:
    if (Cond.size() < 2 || !Cond[1].isReg() ||
        Cond[1].getReg() != LoongArch::R0)
      return false;
    Folded = (Opc == LoongArch::BEQZ) ? TBB : FBB;
    break;
  case LoongArch::BEQ:
  case LoongArch::BNE:
    if (Cond.size() < 3 || !Cond[1].isReg() || !Cond[2].isReg() ||
        Cond[1].getReg() != Cond[2].getReg())
      return false;
    Folded = (Opc == LoongArch::BEQ) ? TBB : FBB;
    break;
  default:
    return Changed;
  }

  // At this point, its legal to optimize.
  TII->removeBranch(MBB);

  // Only need to insert a branch if we're not falling through.
  if (Folded) {
    DebugLoc DL = MBB.findBranchDebugLoc();
    TII->insertBranch(MBB, Folded, nullptr, {}, DL);
  }

  // Update the successors. Remove them all and add back the correct one.
  while (!MBB.succ_empty())
    MBB.removeSuccessor(MBB.succ_end() - 1);

  // If it's a fallthrough, we need to figure out where MBB is going.
  if (!Folded) {
    MachineFunction::iterator Fallthrough = ++MBB.getIterator();
    if (Fallthrough != MBB.getParent()->end())
      MBB.addSuccessor(&*Fallthrough);
  } else
    MBB.addSuccessor(Folded);

  return true;
}

bool LoongArchLateBranchOpt::runOnMachineFunction(MachineFunction &Fn) {
  if (skipFunction(Fn.getFunction()))
    return false;

  auto &ST = Fn.getSubtarget<LoongArchSubtarget>();
  TII = ST.getInstrInfo();

  bool Changed = false;
  for (MachineBasicBlock &MBB : Fn)
    Changed |= runOnBasicBlock(MBB);
  return Changed;
}

FunctionPass *llvm::createLoongArchLateBranchOptPass() {
  return new LoongArchLateBranchOpt();
}
