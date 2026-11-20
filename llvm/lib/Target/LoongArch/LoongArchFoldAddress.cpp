//===-- LoongArchFoldAddress.cpp - Fold address computation into memops ---===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Fold an address computation that is only used by memory operations into the
// memory operands:
//
//   addi.d  $t, $base, C
//   ld.w    $d, $t, O
// =>
//   ld.w    $d, $base, C+O
//
// and
//
//   add.d   $t, $base, $index
//   ld.w    $d, $t, 0
// =>
//   ldx.w   $d, $base, $index
//
//===----------------------------------------------------------------------===//

#include "LoongArch.h"
#include "LoongArchInstrInfo.h"
#include "LoongArchSubtarget.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/MathExtras.h"

using namespace llvm;

#define DEBUG_TYPE "loongarch-fold-address"
#define LOONGARCH_FOLD_ADDRESS_NAME "LoongArch fold address computations"

STATISTIC(NumFoldedAddI, "Number of addi.d folded into memory operands");
STATISTIC(NumFoldedAdd, "Number of add.d folded into indexed memory operands");

namespace {

class LoongArchFoldAddress : public MachineFunctionPass {
public:
  static char ID;

  LoongArchFoldAddress() : MachineFunctionPass(ID) {}

  bool runOnMachineFunction(MachineFunction &MF) override;

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }

  StringRef getPassName() const override { return LOONGARCH_FOLD_ADDRESS_NAME; }

private:
  const LoongArchInstrInfo *TII = nullptr;
  MachineRegisterInfo *MRI = nullptr;

  bool foldAddI(MachineInstr &MI);
  bool foldAdd(MachineInstr &MI);
};

} // end anonymous namespace

char LoongArchFoldAddress::ID = 0;
INITIALIZE_PASS(LoongArchFoldAddress, DEBUG_TYPE, LOONGARCH_FOLD_ADDRESS_NAME,
                false, false)

FunctionPass *llvm::createLoongArchFoldAddressPass() {
  return new LoongArchFoldAddress();
}

// Memory operations with the (value/dest, base, immediate) layout that can be
// turned into an indexed form or have their offset adjusted.
static bool isFoldableMem(unsigned Opc) {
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

// Return the indexed form of a memory operation, or 0 if there is none.
static unsigned getIndexedOpcode(unsigned Opc) {
  switch (Opc) {
  case LoongArch::LD_B:
    return LoongArch::LDX_B;
  case LoongArch::LD_H:
    return LoongArch::LDX_H;
  case LoongArch::LD_W:
    return LoongArch::LDX_W;
  case LoongArch::LD_D:
    return LoongArch::LDX_D;
  case LoongArch::LD_BU:
    return LoongArch::LDX_BU;
  case LoongArch::LD_HU:
    return LoongArch::LDX_HU;
  case LoongArch::LD_WU:
    return LoongArch::LDX_WU;
  case LoongArch::ST_B:
    return LoongArch::STX_B;
  case LoongArch::ST_H:
    return LoongArch::STX_H;
  case LoongArch::ST_W:
    return LoongArch::STX_W;
  case LoongArch::ST_D:
    return LoongArch::STX_D;
  case LoongArch::FLD_S:
    return LoongArch::FLDX_S;
  case LoongArch::FLD_D:
    return LoongArch::FLDX_D;
  case LoongArch::FST_S:
    return LoongArch::FSTX_S;
  case LoongArch::FST_D:
    return LoongArch::FSTX_D;
  case LoongArch::VLD:
    return LoongArch::VLDX;
  case LoongArch::VST:
    return LoongArch::VSTX;
  case LoongArch::XVLD:
    return LoongArch::XVLDX;
  case LoongArch::XVST:
    return LoongArch::XVSTX;
  default:
    return 0;
  }
}

// A register whose value is available at every use: a virtual register (SSA) or
// the frame pointer (stable for the whole function). $sp is deliberately not
// allowed because it can be adjusted by a dynamic alloca or a call sequence.
static bool isStableBase(Register Reg) {
  return Reg.isVirtual() || Reg == LoongArch::R22;
}

// Check that all uses of Reg are memory operations whose base operand is Reg,
// and that Reg is not used by any other operand of these instructions. A
// definition of Reg in the same instruction (e.g. a load writing back to it) is
// allowed.
static bool collectMemUses(MachineRegisterInfo *MRI, Register Reg,
                           SmallVectorImpl<MachineInstr *> &Uses) {
  for (MachineInstr &UseMI : MRI->use_instructions(Reg)) {
    if (UseMI.isDebugInstr())
      return false;
    if (UseMI.getNumExplicitOperands() != 3 || !isFoldableMem(UseMI.getOpcode()))
      return false;
    if (!UseMI.getOperand(1).isReg() || UseMI.getOperand(1).getReg() != Reg ||
        UseMI.getOperand(1).getSubReg())
      return false;
    if (!UseMI.getOperand(2).isImm())
      return false;
    for (unsigned I = 0, E = UseMI.getNumOperands(); I != E; ++I) {
      const MachineOperand &MO = UseMI.getOperand(I);
      if (!MO.isReg() || MO.getReg() != Reg)
        continue;
      if (I == 1 && !MO.isDef())
        continue;
      if (MO.isDef())
        continue;
      return false;
    }
    Uses.push_back(&UseMI);
  }
  return !Uses.empty();
}

bool LoongArchFoldAddress::foldAddI(MachineInstr &MI) {
  if (MI.getNumExplicitOperands() != 3)
    return false;

  MachineOperand &Dst = MI.getOperand(0);
  MachineOperand &Base = MI.getOperand(1);
  MachineOperand &Imm = MI.getOperand(2);
  if (!Dst.isReg() || !Dst.getReg().isVirtual() || Dst.getSubReg() ||
      !Base.isReg() || Base.getSubReg() || !Imm.isImm())
    return false;

  Register DstReg = Dst.getReg();
  Register BaseReg = Base.getReg();
  if (!isStableBase(BaseReg))
    return false;

  SmallVector<MachineInstr *, 8> Uses;
  if (!collectMemUses(MRI, DstReg, Uses))
    return false;

  int64_t Addend = Imm.getImm();
  SmallVector<int64_t, 8> NewOffsets;
  for (MachineInstr *UseMI : Uses) {
    if (!UseMI->getOperand(2).isImm())
      return false;
    int64_t NewOffset = Addend + UseMI->getOperand(2).getImm();
    if (!isInt<12>(NewOffset))
      return false;
    NewOffsets.push_back(NewOffset);
  }

  for (size_t I = 0; I != Uses.size(); ++I) {
    Uses[I]->getOperand(1).setReg(BaseReg);
    Uses[I]->getOperand(2).setImm(NewOffsets[I]);
  }
  MI.eraseFromParent();
  ++NumFoldedAddI;
  return true;
}

bool LoongArchFoldAddress::foldAdd(MachineInstr &MI) {
  if (MI.getNumExplicitOperands() != 3)
    return false;

  MachineOperand &Dst = MI.getOperand(0);
  MachineOperand &LHS = MI.getOperand(1);
  MachineOperand &RHS = MI.getOperand(2);
  if (!Dst.isReg() || !Dst.getReg().isVirtual() || Dst.getSubReg() ||
      !LHS.isReg() || LHS.getSubReg() || !RHS.isReg() || RHS.getSubReg())
    return false;

  Register DstReg = Dst.getReg();
  Register BaseReg = LHS.getReg();
  Register IndexReg = RHS.getReg();
  if (!isStableBase(BaseReg) || !isStableBase(IndexReg))
    return false;

  SmallVector<MachineInstr *, 8> Uses;
  if (!collectMemUses(MRI, DstReg, Uses))
    return false;

  // The indexed forms have no immediate offset, so only offset 0 can fold.
  for (MachineInstr *UseMI : Uses) {
    if (!UseMI->getOperand(2).isImm() || UseMI->getOperand(2).getImm() != 0)
      return false;
    if (!getIndexedOpcode(UseMI->getOpcode()))
      return false;
  }

  for (MachineInstr *UseMI : Uses) {
    UseMI->setDesc(TII->get(getIndexedOpcode(UseMI->getOpcode())));
    UseMI->getOperand(1).setReg(BaseReg);
    UseMI->getOperand(2).ChangeToRegister(IndexReg, /*isDef=*/false);
  }
  MI.eraseFromParent();
  ++NumFoldedAdd;
  return true;
}

bool LoongArchFoldAddress::runOnMachineFunction(MachineFunction &MF) {
  if (skipFunction(MF.getFunction()))
    return false;

  TII = static_cast<const LoongArchInstrInfo *>(
      MF.getSubtarget().getInstrInfo());
  MRI = &MF.getRegInfo();

  bool Changed = false;
  for (MachineBasicBlock &MBB : MF) {
    for (MachineInstr &MI : make_early_inc_range(MBB)) {
      switch (MI.getOpcode()) {
      case LoongArch::ADDI_D:
        Changed |= foldAddI(MI);
        break;
      case LoongArch::ADD_D:
        Changed |= foldAdd(MI);
        break;
      default:
        break;
      }
    }
  }
  return Changed;
}
