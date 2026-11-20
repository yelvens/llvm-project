; RUN: llc -mtriple=loongarch64 -mattr=+d < %s | FileCheck %s

declare void @callee(ptr)

define void @addi_merge() {
  %1 = alloca i8, align 1024
  call void @callee(ptr %1)
  ret void
}

; CHECK-LABEL: addi_merge:
; CHECK: addi.d $sp, $fp, -2048
; CHECK-NEXT: addi.d $sp, $sp, 16
; CHECK-NEXT: ld.d $fp, $sp, 2016

define ptr @sext_w(ptr %p, i64 %i) {
  %t = mul i64 %i, 12884901888
  %s = ashr exact i64 %t, 32
  %q = getelementptr i8, ptr %p, i64 %s
  ret ptr %q
}

; CHECK-LABEL: sext_w:
; CHECK: alsl.d $a1, $a1, $a1, 1
; CHECK-NEXT: slli.d $a1, $a1, 32
; CHECK-NEXT: srai.d $a1, $a1, 32
; CHECK-NEXT: add.d $a0, $a0, $a1
