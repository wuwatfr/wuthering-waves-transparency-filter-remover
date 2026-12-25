; SPDX-License-Identifier: GPL-3.0-only
; Copyright (C) 2026 WuwaTFR contributors
; Generated from paired_rgb_discard.hlsl (see source for commands).

target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%dx.types.Handle = type { i8* }
%dx.types.CBufRet.f32 = type { float, float, float, float }
%TestControls = type { float, float, float, float }

@levels = internal unnamed_addr constant [9 x float] [float 0x3FA99999A0000000, float 0x3FDCCCCCC0000000, float 0x3FEB333340000000, float 0x3FE4CCCCC0000000, float 0x3FC3333340000000, float 0x3FD6666660000000, float 2.500000e-01, float 7.500000e-01, float 0x3FE19999A0000000], align 4
@dx.nothing.a = internal constant [1 x i32] zeroinitializer

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 2, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call float @dx.op.loadInput.f32(i32 4, i32 1, i32 0, i8 0, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %3 = call float @dx.op.loadInput.f32(i32 4, i32 1, i32 0, i8 1, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %4 = call float @dx.op.loadInput.f32(i32 4, i32 1, i32 0, i8 2, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %5 = call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 0, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %6 = call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 1, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %7 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %8 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %9 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 1)  ; CBufferLoadLegacy(handle,regIndex)
  %10 = extractvalue %dx.types.CBufRet.f32 %9, 1
  %11 = fcmp fast ogt float %10, 0.000000e+00
  br i1 %11, label %12, label %35, !dx.controlflow.hints !20

; <label>:12                                      ; preds = %0
  %13 = fptosi float %5 to i32
  %14 = fptosi float %6 to i32
  %15 = srem i32 %13, 3
  %16 = srem i32 %14, 3
  %17 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %18 = mul nsw i32 3, %15
  %19 = add nsw i32 %18, %16
  %20 = getelementptr inbounds [9 x float], [9 x float]* @levels, i32 0, i32 %19
  %21 = load float, float* %20, align 4
  %22 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %23 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 0)  ; CBufferLoadLegacy(handle,regIndex)
  %24 = extractvalue %dx.types.CBufRet.f32 %23, 1
  %25 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 0)  ; CBufferLoadLegacy(handle,regIndex)
  %26 = extractvalue %dx.types.CBufRet.f32 %25, 0
  %27 = call float @dx.op.binary.f32(i32 36, float %26, float %24)  ; FMin(a,b)
  %28 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %29 = fmul fast float %27, 2.000000e+00
  %30 = fsub fast float %29, %21
  %31 = call float @dx.op.binary.f32(i32 35, float %30, float 0.000000e+00)  ; FMax(a,b)
  %32 = call float @dx.op.binary.f32(i32 36, float %31, float 1.000000e+00)  ; FMin(a,b)
  %33 = fadd fast float %32, 2.500000e-01
  %34 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  br label %35

; <label>:35                                      ; preds = %12, %0
  %36 = phi float [ %33, %12 ], [ 1.000000e+00, %0 ]
  %37 = call float @dx.op.unary.f32(i32 7, float %36)  ; Saturate(value)
  %38 = call float @dx.op.binary.f32(i32 36, float %37, float 1.000000e+00)  ; FMin(a,b)
  %39 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %40 = fsub fast float %38, 5.000000e-01
  %41 = fcmp fast olt float %40, 0.000000e+00
  call void @dx.op.discard(i32 82, i1 %41)  ; Discard(condition)
  %42 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %43 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %44 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 1)  ; CBufferLoadLegacy(handle,regIndex)
  %45 = extractvalue %dx.types.CBufRet.f32 %44, 1
  %46 = fcmp fast ogt float %45, 0.000000e+00
  br i1 %46, label %47, label %70, !dx.controlflow.hints !20

; <label>:47                                      ; preds = %35
  %48 = fptosi float %5 to i32
  %49 = fptosi float %6 to i32
  %50 = srem i32 %48, 3
  %51 = srem i32 %49, 3
  %52 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %53 = mul nsw i32 3, %50
  %54 = add nsw i32 %53, %51
  %55 = getelementptr inbounds [9 x float], [9 x float]* @levels, i32 0, i32 %54
  %56 = load float, float* %55, align 4
  %57 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %58 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 0)  ; CBufferLoadLegacy(handle,regIndex)
  %59 = extractvalue %dx.types.CBufRet.f32 %58, 1
  %60 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 0)  ; CBufferLoadLegacy(handle,regIndex)
  %61 = extractvalue %dx.types.CBufRet.f32 %60, 0
  %62 = call float @dx.op.binary.f32(i32 36, float %61, float %59)  ; FMin(a,b)
  %63 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %64 = fmul fast float %62, 2.000000e+00
  %65 = fsub fast float %64, %56
  %66 = call float @dx.op.binary.f32(i32 35, float %65, float 0.000000e+00)  ; FMax(a,b)
  %67 = call float @dx.op.binary.f32(i32 36, float %66, float 1.000000e+00)  ; FMin(a,b)
  %68 = fadd fast float %67, 2.500000e-01
  %69 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  br label %70

; <label>:70                                      ; preds = %47, %35
  %71 = phi float [ %68, %47 ], [ 1.000000e+00, %35 ]
  %72 = call float @dx.op.unary.f32(i32 7, float %71)  ; Saturate(value)
  %73 = call float @dx.op.binary.f32(i32 36, float %72, float 1.000000e+00)  ; FMin(a,b)
  %74 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %75 = fmul fast float %2, %73
  %76 = fmul fast float %3, %73
  %77 = fmul fast float %4, %73
  %78 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  %79 = call float @dx.op.unary.f32(i32 23, float %75)  ; Log(value)
  %80 = call float @dx.op.unary.f32(i32 23, float %76)  ; Log(value)
  %81 = call float @dx.op.unary.f32(i32 23, float %77)  ; Log(value)
  %82 = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59, %dx.types.Handle %1, i32 0)  ; CBufferLoadLegacy(handle,regIndex)
  %83 = extractvalue %dx.types.CBufRet.f32 %82, 2
  %84 = fmul fast float %79, %83
  %85 = fmul fast float %80, %83
  %86 = fmul fast float %81, %83
  %87 = call float @dx.op.unary.f32(i32 21, float %84)  ; Exp(value)
  %88 = call float @dx.op.unary.f32(i32 21, float %85)  ; Exp(value)
  %89 = call float @dx.op.unary.f32(i32 21, float %86)  ; Exp(value)
  %90 = load i32, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @dx.nothing.a, i32 0, i32 0)
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 0, float %87)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 1, float %88)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 2, float %89)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 3, float 1.000000e+00)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  ret void
}

; Function Attrs: nounwind readnone
declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32) #0

; Function Attrs: nounwind
declare void @dx.op.storeOutput.f32(i32, i32, i32, i8, float) #1

; Function Attrs: nounwind
declare void @dx.op.discard(i32, i1) #1

; Function Attrs: nounwind readnone
declare float @dx.op.unary.f32(i32, float) #0

; Function Attrs: nounwind readnone
declare float @dx.op.binary.f32(i32, float, float) #0

; Function Attrs: nounwind readonly
declare %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32, %dx.types.Handle, i32) #2

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #2

attributes #0 = { nounwind readnone }
attributes #1 = { nounwind }
attributes #2 = { nounwind readonly }

!llvm.ident = !{!0}
!dx.version = !{!1}
!dx.valver = !{!2}
!dx.shaderModel = !{!3}
!dx.resources = !{!4}
!dx.viewIdState = !{!7}
!dx.entryPoints = !{!8}

!0 = !{!"dxcoob 1.9.2602.24 (d355aa836)"}
!1 = !{i32 1, i32 0}
!2 = !{i32 1, i32 9}
!3 = !{!"ps", i32 6, i32 0}
!4 = !{null, null, !5, null}
!5 = !{!6}
!6 = !{i32 0, %TestControls* undef, !"", i32 0, i32 0, i32 1, i32 24, null}
!7 = !{[9 x i32] [i32 7, i32 4, i32 7, i32 7, i32 0, i32 0, i32 1, i32 2, i32 4]}
!8 = !{void ()* @main, !"main", !9, !4, !19}
!9 = !{!10, !16, null}
!10 = !{!11, !14}
!11 = !{i32 0, !"SV_Position", i8 9, i8 3, !12, i8 4, i32 1, i8 4, i32 0, i8 0, !13}
!12 = !{i32 0}
!13 = !{i32 3, i32 3}
!14 = !{i32 1, !"COLOR", i8 9, i8 0, !12, i8 2, i32 1, i8 3, i32 1, i8 0, !15}
!15 = !{i32 3, i32 7}
!16 = !{!17}
!17 = !{i32 0, !"SV_Target", i8 9, i8 16, !12, i8 0, i32 1, i8 4, i32 0, i8 0, !18}
!18 = !{i32 3, i32 15}
!19 = !{i32 0, i64 1}
!20 = distinct !{!20, !"dx.controlflow.hints", i32 1}
