cmake_minimum_required(VERSION 3.25)
project(WorkBinaries LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(/utf-8)

# =============================================================================
# 使用 vcpkg 时（你已安装 opencv、onnxruntime 等），配置 CMake 务必带上工具链：
#
#   cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=D:/vcpkg/scripts/buildsystems/vcpkg.cmake
#
# 这样会由 vcpkg 提供 OpenCV / ONNX Runtime，不必再手写 C:/opencv、C:/onnxruntime。
# =============================================================================

# ----- OpenCV 走 vcpkg -----
find_package(OpenCV REQUIRED COMPONENTS core imgproc highgui)

# ----- ONNX Runtime 1.19.2（CUDA 12 原生，仅 CUDA EP）-----
set(ORT_GPU_ROOT "E:/onnxruntime-win-x64-gpu-1.17.1/onnxruntime-win-x64-gpu-1.17.1" CACHE PATH "ONNX Runtime GPU zip root")

# ----- CUDA 12.6 路径（复制运行时 DLL 到 exe 目录）-----
set(CUDA_DIR "D:/Program Files/NVIDIA GPU Computing Toolkit/CUDA/v12.6" CACHE PATH "CUDA Toolkit 根目录")

# ---------- FinalTriggerBot（ONNX Runtime 1.19.2 + CUDA EP + wyhkm.dll）----------
add_executable(FinalTriggerBot WIN32 FinalTriggerBot.cpp)
target_include_directories(FinalTriggerBot PRIVATE
    "${ORT_GPU_ROOT}/include"
)
target_link_directories(FinalTriggerBot PRIVATE
    "${ORT_GPU_ROOT}/lib"
    "${CUDA_DIR}/lib/x64"
)
target_link_libraries(FinalTriggerBot PRIVATE
    ${OpenCV_LIBS}
    onnxruntime
    onnxruntime_providers_cuda
    cudart
    d3d11
    dxgi
    gdiplus
)
target_compile_definitions(FinalTriggerBot PRIVATE
    UNICODE
    _UNICODE
)

# 复制 ORT 全部 DLL（含 CUDA provider）
add_custom_command(TARGET FinalTriggerBot POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${ORT_GPU_ROOT}/lib"
    $<TARGET_FILE_DIR:FinalTriggerBot>
)
# 复制 CUDA 12 运行时 DLLs + cuDNN 8→9 别名（ORT 1.19 需要 cudnn64_9.dll，系统只有 v8）
add_custom_command(TARGET FinalTriggerBot POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUDA_DIR}/bin/cudart64_12.dll"
    "$<TARGET_FILE_DIR:FinalTriggerBot>/cudart64_12.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUDA_DIR}/bin/cublas64_12.dll"
    "$<TARGET_FILE_DIR:FinalTriggerBot>/cublas64_12.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUDA_DIR}/bin/cublasLt64_12.dll"
    "$<TARGET_FILE_DIR:FinalTriggerBot>/cublasLt64_12.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUDA_DIR}/bin/cufft64_11.dll"
    "$<TARGET_FILE_DIR:FinalTriggerBot>/cufft64_11.dll"
    # cuDNN: 系统装的是 v8，ORT 1.19 CUDA EP 需要 v9，复制 v8 文件为 v9 名
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUDA_DIR}/bin/cudnn64_8.dll"
    "$<TARGET_FILE_DIR:FinalTriggerBot>/cudnn64_9.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUDA_DIR}/bin/cudnn_ops_infer64_8.dll"
    "$<TARGET_FILE_DIR:FinalTriggerBot>/cudnn_ops_infer64_9.dll"
)

# ---------- AutoAim（IbInputSimulator/main.cpp：TensorRT + CUDA，一般不在 vcpkg 里）----------
option(BUILD_AUTOAIM "编译 AutoAim（需本机 TensorRT + CUDA 路径）" OFF)

if(BUILD_AUTOAIM)
    set(TensorRT_DIR "D:/TensorRT-10.10.0.31" CACHE PATH "TensorRT 根目录")
    set(CUDA_DIR "D:/Program Files/NVIDIA GPU Computing Toolkit/CUDA/v12.6" CACHE PATH "CUDA Toolkit 根目录")

    add_executable(AutoAim IbInputSimulator/main.cpp)
    target_include_directories(AutoAim PRIVATE
        "${TensorRT_DIR}/include"
        "${CUDA_DIR}/include"
        "${PROJECT_SOURCE_DIR}/IbInputSimulator"
    )
    target_link_directories(AutoAim PRIVATE
        "${TensorRT_DIR}/lib"
        "${CUDA_DIR}/lib/x64"
    )
    target_link_libraries(AutoAim PRIVATE
        ${OpenCV_LIBS}
        onnxruntime
        nvinfer
        nvonnxparser
        cudart
    )

    add_custom_command(TARGET AutoAim POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/IbInputSimulator/IbInputSimulator.dll"
        $<TARGET_FILE_DIR:AutoAim>
    )
endif()