// mf_export.h — DLL 导出/导入宏。
//
// 构建 DLL 时(mf_physics 目标定义 MF_BUILD_DLL)符号导出;
// 调用方链接导入库时符号按 dllimport 声明。
//
// ⚠ 只有 api.cpp 所在的 DLL 目标会定义 MF_BUILD_DLL。
//   域内头文件一律不用 MF_API —— 导出面必须恰好是 api.h 的两个 C ABI。

#pragma once

#ifdef _WIN32
#ifdef MF_BUILD_DLL
#define MF_API __declspec(dllexport)
#else
#define MF_API __declspec(dllimport)
#endif
#else
#define MF_API __attribute__((visibility("default")))
#endif
