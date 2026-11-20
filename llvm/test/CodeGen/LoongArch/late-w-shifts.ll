; RUN: llc -mtriple=loongarch32 < %s | FileCheck %s

define i8 @ashr_i8(i8 %x, i8 %y) {
  %s = ashr i8 %x, %y
  ret i8 %s
}

; CHECK-LABEL: ashr_i8:
; CHECK: slli.w $a0, $a0, 24
; CHECK-NEXT: srai.w $a0, $a0, 24
; CHECK-NEXT: sra.w $a0, $a0, $a1

define i16 @ashr_i16(i16 %x, i16 %y) {
  %s = ashr i16 %x, %y
  ret i16 %s
}

; CHECK-LABEL: ashr_i16:
; CHECK: slli.w $a0, $a0, 16
; CHECK-NEXT: srai.w $a0, $a0, 16
; CHECK-NEXT: sra.w $a0, $a0, $a1
