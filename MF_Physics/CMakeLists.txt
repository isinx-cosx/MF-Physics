cmake_minimum_required(VERSION 3.16)
project(mf_physics CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# DLL 与测试程序统一输出到 build/bin，保证运行时能找到 DLL。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ── 源文件清单（单一真源）───────────────────────────────────────────────────
#
# sources.txt 同时被 tools/build-cl.bat 读取。CMake 的 VS 生成器与 Ninja 都靠
# CreatePipe 捕获子进程输出，而 CreatePipe 底层是命名管道；受限环境下会静默
# 挂起。build-cl.bat 直调 cl.exe 绕开该限制，但它必须看到同一份清单，
# 否则两条路径会漂移（一处能编过、另一处漏文件）。
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/sources.txt" MF_PHYSICS_SOURCE_LINES)
set(MF_PHYSICS_SOURCES "")
foreach(_line IN LISTS MF_PHYSICS_SOURCE_LINES)
    string(STRIP "${_line}" _l)
    if(NOT _l STREQUAL "" AND NOT _l MATCHES "^#")
        list(APPEND MF_PHYSICS_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/${_l}")
    endif()
endforeach()
list(LENGTH MF_PHYSICS_SOURCES _n_src)
if(_n_src EQUAL 0)
    message(FATAL_ERROR "sources.txt 为空或缺失：${CMAKE_CURRENT_SOURCE_DIR}/sources.txt")
endif()
message(STATUS "mf_physics: ${_n_src} 个核心源文件")

# ── 引擎内核（静态库）───────────────────────────────────────────────────────
#
# 除 api.cpp 外的全部实现。**不定义 MF_BUILD_DLL**，且域内头文件不使用
# MF_API —— 导出面只剩 api.h 的两个 C ABI 函数。
# 这样 DLL 边界不暴露 std::string / std::vector，内部签名可自由重构
# 而不牵动 ABI。
add_library(mf_physics_core STATIC ${MF_PHYSICS_SOURCES})

target_include_directories(mf_physics_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

if(MSVC)
    target_compile_options(mf_physics_core PRIVATE /utf-8 /W4)
else()
    target_compile_options(mf_physics_core PRIVATE -Wall -Wextra)
endif()

# ── 对外 DLL：只含 C ABI 包装 ────────────────────────────────────────────────
#
# 这是**唯一**定义 MF_BUILD_DLL 的目标，也就是唯一会 dllexport 的目标。
add_library(mf_physics SHARED api.cpp)
target_link_libraries(mf_physics PRIVATE mf_physics_core)
target_compile_definitions(mf_physics PRIVATE MF_BUILD_DLL)

if(MSVC)
    target_compile_options(mf_physics PRIVATE /utf-8 /W4)
    # ⚠ 必须强制全量纳入 core。
    # 每个 *_api.cpp 靠一个**没有外部引用的全局对象**注册：
    #     struct Registrar { Registrar() { register_all(); } };
    #     const Registrar g_xxx_registrar;
    # 链接静态库时，链接器只抽取"解决了未定义符号"的目标文件；这些注册器
    # 不被任何符号引用 → 整个 *_api.cpp 被丢弃 → 注册表为空 → 全部 action
    # 集体消失。而这种失效是**静默的**：DLL 照常加载、function_exists 照常
    # 能调，只是每个 action 都返回"未找到函数: xxx"。
    # 守住它的是 test_contract 对 list_functions 的 count 断言。
    target_link_options(mf_physics PRIVATE
        "/WHOLEARCHIVE:$<TARGET_FILE:mf_physics_core>")
endif()

# ── 对外链接入口 ────────────────────────────────────────────────────────────
#
# 命名空间化别名，消费方（CI、其它工具）据此链接，不依赖内部目标名：
#   MFPhysics::engine —— 全部物理实现（静态库）
#   MFPhysics::cabi   —— 只有两个导出函数的薄 DLL
add_library(MFPhysics::engine ALIAS mf_physics_core)
add_library(MFPhysics::cabi   ALIAS mf_physics)

# ── 测试 ────────────────────────────────────────────────────────────────────
enable_testing()

add_executable(test_contract tests/test_contract.cpp)
target_link_libraries(test_contract PRIVATE mf_physics mf_physics_core)
target_include_directories(test_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    target_compile_options(test_contract PRIVATE /utf-8 /W4)
endif()
add_test(NAME contract COMMAND test_contract)

add_executable(test_physics tests/test_physics.cpp)
target_link_libraries(test_physics PRIVATE mf_physics mf_physics_core)
target_include_directories(test_physics PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    target_compile_options(test_physics PRIVATE /utf-8 /W4)
endif()
add_test(NAME physics COMMAND test_physics)

# compute/ 地基层的自检：纯头文件，不链接引擎 DLL
add_executable(test_compute tests/test_compute.cpp)
target_include_directories(test_compute PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    target_compile_options(test_compute PRIVATE /utf-8 /W4)
endif()
add_test(NAME compute COMMAND test_compute)

# 3D 引擎自检：core3d 目前是头文件实现，同样不链接 DLL
add_executable(test_physics3d tests/test_physics3d.cpp)
target_include_directories(test_physics3d PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    target_compile_options(test_physics3d PRIVATE /utf-8 /W4)
endif()
add_test(NAME physics3d COMMAND test_physics3d)

# 通用调用探针（非回归）：不必启动宿主就能观察引擎真实返回
add_executable(probe_call tests/probe_call.cpp)
target_link_libraries(probe_call PRIVATE mf_physics mf_physics_core)
target_include_directories(probe_call PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    target_compile_options(probe_call PRIVATE /utf-8 /W4)
endif()
