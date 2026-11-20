; RUN: llc -mtriple=loongarch64 < %s | FileCheck %s
target datalayout = "e-m:e-p:64:64-i64:64-i128:128-n32:64-S128"
target triple = "loongarch64-unknown-linux-gnu"

%struct.stream_s = type { ptr, ptr, ptr, i32, i8, i8, i64, %struct.stream_procs, i32, ptr, ptr, i16, i32 }
%struct.stream_procs = type { ptr, ptr, ptr, ptr, ptr, ptr }

define i32 @sxread(ptr %0, i1 %1, ptr %2, i64 %3, i32 %4, i64 %5) {
  %7 = alloca %struct.stream_s, align 8
  %8 = getelementptr i8, ptr null, i64 -1
  br i1 %1, label %24, label %9

9:                                                ; preds = %6
  %10 = getelementptr i8, ptr %7, i64 40
  br label %11

11:                                               ; preds = %20, %9
  %12 = phi i32 [ 1, %9 ], [ 0, %20 ]
  br label %13

13:                                               ; preds = %16, %11
  %14 = phi i32 [ 0, %11 ], [ %19, %16 ]
  %15 = phi ptr [ null, %11 ], [ %18, %16 ]
  br i1 %1, label %20, label %16

16:                                               ; preds = %13
  %17 = call i32 @llvm.umin.i32(i32 %14, i32 0)
  call void @llvm.memcpy.p0.p0.i64(ptr %15, ptr null, i64 %3, i1 false)
  %18 = getelementptr i8, ptr %15, i64 %5
  %19 = or i32 %14, %4
  br label %13

20:                                               ; preds = %13
  store ptr null, ptr %2, align 8
  %21 = or i32 %12, 1
  %22 = zext i32 %21 to i64
  %23 = getelementptr i8, ptr %8, i64 %22
  store ptr %23, ptr null, align 8
  store i32 0, ptr null, align 8
  store i8 0, ptr null, align 1
  call void @llvm.memcpy.p0.p0.i64(ptr %10, ptr %0, i64 48, i1 false)
  store i8 0, ptr %0, align 4
  br label %11

24:                                               ; preds = %6
  store ptr %8, ptr %2, align 8
  ret i32 0
}

; Function Attrs: nocallback nofree nosync nounwind willreturn memory(argmem: readwrite)
declare void @llvm.memcpy.p0.p0.i64(ptr noalias writeonly captures(none), ptr noalias readonly captures(none), i64, i1 immarg) #0

; Function Attrs: nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umin.i32(i32, i32) #1

; uselistorder directives
uselistorder ptr @llvm.memcpy.p0.p0.i64, { 1, 0 }

attributes #0 = { nocallback nofree nosync nounwind willreturn memory(argmem: readwrite) }
attributes #1 = { nocallback nocreateundeforpoison nofree nosync nounwind speculatable willreturn memory(none) }

; CHECK-LABEL: sxread:
; CHECK: addi.d $a1, $sp, 56
; CHECK-NEXT: vst $vr0, $a1, 0
; CHECK: vst $vr0, $a1, 16
; CHECK: vst $vr0, $a1, 32
