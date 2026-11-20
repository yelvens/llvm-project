; RUN: llc -mtriple=loongarch64 < %s | FileCheck %s
target datalayout = "e-m:e-p:64:64-i64:64-i128:128-n32:64-S128"
target triple = "loongarch64-unknown-linux-gnu"

define i32 @Ppmd7_DecodeSymbol(ptr %0, i1 %1) {
  %3 = getelementptr i8, ptr %0, i64 2672
  %4 = getelementptr [128 x i8], ptr %3, i64 0
  %5 = load i16, ptr %4, align 2
  br i1 %1, label %6, label %common.ret

common.ret:                                       ; preds = %6, %2
  ret i32 0

6:                                                ; preds = %2
  %7 = zext i16 %5 to i32
  %8 = or i32 %7, 0
  store i16 0, ptr %3, align 2
  br label %common.ret
}

; CHECK-LABEL: Ppmd7_DecodeSymbol:
; CHECK: add.d $a0, $a0, $a1
; CHECK-NEXT: st.h $zero, $a0, 0
