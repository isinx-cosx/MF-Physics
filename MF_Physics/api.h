#pragma once

#include "mf_export.h"

#ifdef __cplusplus
extern "C" {
#endif

// 查询注册表中是否存在名为 name 的 action。
// nullptr 返回 false。
MF_API bool function_exists(const char* name);

// 以 JSON 调用注册的函数。
//   name:       action 名
//   args_json:  参数 JSON 对象，如 "{\"dt\":0.016}"
//   out_buffer: 输出缓冲区，写入结果 JSON 字符串（含结尾 '\0'）
//   out_size:   缓冲区字节数
// 返回：结果 JSON 的字节数（不含 '\0'）；空指针/缓冲不足返回 -1。
//
// 信封形状与 MF-Mathematics 的 math_call 逐字一致：{"isError":bool,"value":...}
MF_API int physics_call(const char* name, const char* args_json,
                        char* out_buffer, int out_size);

#ifdef __cplusplus
}
#endif
