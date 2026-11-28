// probe_call.cpp — 通用调用探针。
//
// 不必启动宿主就能直接观察引擎对某组输入的真实返回，用于核对字段语义、
// 错误信息、数值精度这类「契约」层面的问题。
//
// 用法：
//   probe_call list_functions {}
//   probe_call physics_info {}
//   probe_call --has world_step
//
// 退出码：0 成功；1 --has 判定为否；2 用法错误；3 调用失败(-1)。

#include "api.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr std::size_t kProbeBufSize = 4 * 1024 * 1024;

int call_and_print(const std::string& name, const std::string& args) {
    std::vector<char> buf(kProbeBufSize);
    const int n = physics_call(name.c_str(), args.c_str(), buf.data(),
                               static_cast<int>(buf.size()));
    if (n < 0) {
        std::cerr << "physics_call(\"" << name
                  << "\") 返回 -1：缓冲区不足（" << kProbeBufSize
                  << " 字节）或参数非法\n";
        return 3;
    }
    std::cout.write(buf.data(), n);
    std::cout << "\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "用法: probe_call <action> <args_json>\n"
                     "      probe_call --has <action>\n";
        return 2;
    }
    const std::string first = argv[1];
    if (first == "--has") {
        if (argc < 3) {
            std::cerr << "用法: probe_call --has <action>\n";
            return 2;
        }
        const bool ok = function_exists(argv[2]);
        std::cout << (ok ? "yes" : "no") << "\n";
        return ok ? 0 : 1;
    }
    const std::string args = (argc >= 3) ? argv[2] : "{}";
    return call_and_print(first, args);
}
