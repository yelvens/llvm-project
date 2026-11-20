; RUN: llc -mtriple=loongarch64 < %s | FileCheck %s

declare i1 @llvm.is.fpclass.f32(float, i32 immarg)

define i32 @fpclass_zext(float %x) {
  %c = call i1 @llvm.is.fpclass.f32(float %x, i32 1)
  %z = zext i1 %c to i32
  ret i32 %z
}

; CHECK-LABEL: fpclass_zext:
; CHECK: andi $a0, $a0, 1
; CHECK: sltu $a0, $zero, $a0
; CHECK-NEXT: andi $a0, $a0, 1
; CHECK-NEXT: ret
