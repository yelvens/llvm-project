; RUN: llc -mtriple=loongarch64 < %s | FileCheck %s
target datalayout = "e-m:e-p:64:64-i64:64-i128:128-n32:64-S128"
target triple = "loongarch64-unknown-linux-gnu"

; Function Attrs: nocallback nofree nosync nounwind willreturn memory(argmem: readwrite)
declare void @llvm.memcpy.p0.p0.i64(ptr noalias writeonly captures(none), ptr noalias readonly captures(none), i64, i1 immarg) #0

define i32 @XzUnpacker_Code(ptr %0, ptr %1, i32 %2, i64 %3, i64 %4, i1 %5) {
  br label %7

7:                                                ; preds = %16, %13, %12, %6
  %8 = phi ptr [ null, %6 ], [ null, %13 ], [ null, %12 ], [ %15, %16 ]
  %9 = load i32, ptr %0, align 8
  %10 = icmp eq i32 %9, 1
  br i1 %10, label %11, label %12

11:                                               ; preds = %7
  ret i32 0

12:                                               ; preds = %7
  %cond = icmp eq i32 %2, 3
  br i1 %cond, label %13, label %7

13:                                               ; preds = %12
  %14 = getelementptr i8, ptr %0, i64 768
  call void @llvm.memcpy.p0.p0.i64(ptr %14, ptr %8, i64 %3, i1 false)
  store i64 0, ptr %1, align 8
  %15 = getelementptr i8, ptr %8, i64 %4
  br i1 %5, label %16, label %7

16:                                               ; preds = %13
  %17 = load i32, ptr %14, align 8
  %18 = call i32 null(ptr null, i64 0)
  %19 = icmp eq i32 %17, 0
  br i1 %19, label %7, label %20

20:                                               ; preds = %16
  ret i32 0
}

attributes #0 = { nocallback nofree nosync nounwind willreturn memory(argmem: readwrite) }

; CHECK-LABEL: XzUnpacker_Code:
; CHECK: pcaddu18i $ra, %call36(memcpy)
; CHECK-NEXT: jirl $ra, $ra, 0
; CHECK-NOT: addi.d $a0, $s2, 768
; CHECK: ld.w $s3, $s2, 768
