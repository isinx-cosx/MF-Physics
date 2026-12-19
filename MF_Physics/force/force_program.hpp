#pragma once

/**
 * force_program.hpp —— 外部力程序：用**规则**或**表达式**给物体施加外力。
 *
 * 为什么不用 Lua / JS / Python 嵌脚本：
 *   · 引入依赖（本项目坚持零第三方库）；
 *   · 浮点行为随版本漂移，破坏"同一 dt 序列逐位相同"的确定性承诺；
 *   · 沙箱、超时、错误信息翻译都要自己再写一套，最终代码量不比求值器少。
 *
 * 这里给出的是**受限求值器**：
 *   · 只支持算术、几个初等函数、少数变量；
 *   · 编译成 RPN 后每条规则在每步只跑一次栈机，不解析字符串、不分配内存；
 *   · 有硬预算（规则数 / 表达式长度 / 求值步数），写错只会报错，不会卡死。
 *
 * 使用约定：
 *   · 力是**当帧输入**，不是状态 —— 引擎每步结束会清零，规则每步重新施加；
 *   · 求值失败（除零、NaN、超预算）时该规则**整条跳过**并记录错误，
 *     不会把 NaN 写进世界。一个 NaN 会在几帧内污染整个场景。
 */

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace mf::force {

/** 求值时的变量表。是**值**不是引用 —— 每步按物体现算。 */
struct VarSet {
    double t = 0.0;
    double dt = 0.0;
    double x = 0.0;
    double y = 0.0;
    double vx = 0.0;
    double vy = 0.0;
    double m = 1.0;
    double id = 0.0;
};

/** 预算。超限一律报错，不静默截断 —— 截断会让物理变成"看起来对但少了一半力"。 */
struct Limits {
    static constexpr int kMaxRules = 64;
    static constexpr std::size_t kMaxExprLength = 512;
    static constexpr int kMaxEvalSteps = 1024;
    static constexpr int kMaxStack = 48;
};

/**
 * 编译后的表达式（RPN）。
 *
 * 为什么存 RPN 而不是语法树：求值时不需要递归、不需要指针追逐，
 * 一个定长数组当栈就能跑完，且天然没有栈溢出风险。
 */
class Expression {
public:
    enum class Op : unsigned char {
        Num, Var,
        Add, Sub, Mul, Div, Pow,
        Sin, Cos, Tan, Sqrt, Abs, Exp, Log, Neg,
        Min, Max, Clamp,
    };

    struct Instr {
        Op op = Op::Num;
        double imm = 0.0;
        int var = 0;
    };

    /** 编译。失败时 `err` 是中文原因（含位置），并保持"未编译"状态。 */
    bool compile(std::string_view src, std::string& err) {
        code_.clear();
        src_ = std::string(src);
        p_ = 0;
        end_ = src.size();
        err_.clear();
        if (src.size() > Limits::kMaxExprLength) {
            err = "表达式过长（上限 512 字符）";
            return false;
        }
        parse_expr();
        skip_ws();
        if (err_.empty() && p_ < end_) {
            err_ = "表达式在位置 " + std::to_string(p_) + " 处有多余内容";
        }
        if (err_.empty() && code_.empty()) {
            err_ = "表达式为空";
        }
        if (!err_.empty()) {
            code_.clear();
            err = err_;
            return false;
        }
        return true;
    }

    bool ok() const { return !code_.empty() && err_.empty(); }

    /**
     * 求值。遇到除零 / 非有限结果 / 栈异常时返回 NaN，
     * 调用方必须用 `std::isfinite` 检查后再写入世界。
     */
    double eval(const VarSet& v) const {
        if (!ok()) return std::nan("");
        double st[Limits::kMaxStack] = {0.0};
        int sp = 0;
        for (const Instr& in : code_) {
            switch (in.op) {
            case Op::Num: st[sp++] = in.imm; break;
            case Op::Var: st[sp++] = var_value(in.var, v); break;
            case Op::Neg: if (sp < 1) return std::nan(""); st[sp - 1] = -st[sp - 1]; break;
            case Op::Sin: if (sp < 1) return std::nan(""); st[sp - 1] = std::sin(st[sp - 1]); break;
            case Op::Cos: if (sp < 1) return std::nan(""); st[sp - 1] = std::cos(st[sp - 1]); break;
            case Op::Tan: if (sp < 1) return std::nan(""); st[sp - 1] = std::tan(st[sp - 1]); break;
            case Op::Sqrt: {
                if (sp < 1 || st[sp - 1] < 0.0) return std::nan("");
                st[sp - 1] = std::sqrt(st[sp - 1]);
                break;
            }
            case Op::Abs: if (sp < 1) return std::nan(""); st[sp - 1] = std::fabs(st[sp - 1]); break;
            case Op::Exp: if (sp < 1) return std::nan(""); st[sp - 1] = std::exp(st[sp - 1]); break;
            case Op::Log: {
                if (sp < 1 || st[sp - 1] <= 0.0) return std::nan("");
                st[sp - 1] = std::log(st[sp - 1]);
                break;
            }
            case Op::Add:
            case Op::Sub:
            case Op::Mul:
            case Op::Div:
            case Op::Pow:
            case Op::Min:
            case Op::Max: {
                if (sp < 2) return std::nan("");
                const double b = st[--sp];
                double& a = st[sp - 1];
                switch (in.op) {
                case Op::Add: a += b; break;
                case Op::Sub: a -= b; break;
                case Op::Mul: a *= b; break;
                case Op::Div:
                    if (b == 0.0) return std::nan("");  // 除零明确报错，不产生 ±Inf
                    a /= b;
                    break;
                case Op::Pow: a = std::pow(a, b); break;
                case Op::Min: a = a < b ? a : b; break;
                default: a = a > b ? a : b; break;
                }
                break;
            }
            case Op::Clamp: {
                if (sp < 3) return std::nan("");
                const double hi = st[--sp];
                const double lo = st[--sp];
                double& a = st[sp - 1];
                a = a < lo ? lo : (a > hi ? hi : a);
                break;
            }
            }
            if (sp > Limits::kMaxStack) return std::nan("");
        }
        if (sp != 1) return std::nan("");
        return std::isfinite(st[0]) ? st[0] : std::nan("");
    }

    const std::string& source() const { return src_; }

private:
    static double var_value(int idx, const VarSet& v) {
        switch (idx) {
        case 0: return v.t;
        case 1: return v.dt;
        case 2: return v.x;
        case 3: return v.y;
        case 4: return v.vx;
        case 5: return v.vy;
        case 6: return v.m;
        default: return v.id;
        }
    }

    static int var_index(std::string_view name) {
        if (name == "t") return 0;
        if (name == "dt") return 1;
        if (name == "x") return 2;
        if (name == "y") return 3;
        if (name == "vx") return 4;
        if (name == "vy") return 5;
        if (name == "m") return 6;
        if (name == "id") return 7;
        return -1;
    }

    void skip_ws() {
        while (p_ < end_ && (src_[p_] == ' ' || src_[p_] == '\t' || src_[p_] == '\n')) ++p_;
    }

    bool eat(char c) {
        skip_ws();
        if (p_ < end_ && src_[p_] == c) { ++p_; return true; }
        return false;
    }

    void emit(Op op, double imm = 0.0, int var = 0) {
        if (static_cast<int>(code_.size()) > Limits::kMaxEvalSteps) {
            err_ = "表达式指令过多";
            return;
        }
        code_.push_back(Instr{op, imm, var});
    }

    // expr := term (('+'|'-') term)*
    void parse_expr() {
        parse_term();
        while (err_.empty()) {
            skip_ws();
            if (eat('+')) { parse_term(); emit(Op::Add); }
            else if (eat('-')) { parse_term(); emit(Op::Sub); }
            else break;
        }
    }

    // term := factor (('*'|'/') factor)*
    void parse_term() {
        parse_unary();
        while (err_.empty()) {
            skip_ws();
            if (eat('*')) { parse_unary(); emit(Op::Mul); }
            else if (eat('/')) { parse_unary(); emit(Op::Div); }
            else break;
        }
    }

    // unary := '-' unary | power
    void parse_unary() {
        skip_ws();
        if (eat('-')) { parse_unary(); emit(Op::Neg); return; }
        if (eat('+')) { parse_unary(); return; }
        parse_power();
    }

    // power := primary ('^' unary)?   —— 右结合
    void parse_power() {
        parse_primary();
        if (err_.empty()) {
            skip_ws();
            if (eat('^')) { parse_unary(); emit(Op::Pow); }
        }
    }

    void parse_primary() {
        skip_ws();
        if (err_.empty() && p_ < end_ && src_[p_] == '(') {
            ++p_;
            parse_expr();
            if (!eat(')')) err_ = "缺少右括号";
            return;
        }
        if (err_.empty() && p_ < end_ && (std::isdigit(static_cast<unsigned char>(src_[p_])) ||
                                          src_[p_] == '.')) {
            parse_number();
            return;
        }
        if (err_.empty() && p_ < end_ && std::isalpha(static_cast<unsigned char>(src_[p_]))) {
            parse_ident();
            return;
        }
        if (err_.empty()) err_ = "表达式在位置 " + std::to_string(p_) + " 处无法解析";
    }

    void parse_number() {
        const std::size_t start = p_;
        while (p_ < end_ && (std::isdigit(static_cast<unsigned char>(src_[p_])) || src_[p_] == '.')) {
            ++p_;
        }
        // 科学计数法
        if (p_ < end_ && (src_[p_] == 'e' || src_[p_] == 'E')) {
            const std::size_t save = p_;
            ++p_;
            if (p_ < end_ && (src_[p_] == '+' || src_[p_] == '-')) ++p_;
            if (p_ < end_ && std::isdigit(static_cast<unsigned char>(src_[p_]))) {
                while (p_ < end_ && std::isdigit(static_cast<unsigned char>(src_[p_]))) ++p_;
            } else {
                p_ = save;  // 不是指数，回退
            }
        }
        const std::string text(src_.substr(start, p_ - start));
        double v = 0.0;
        try {
            v = std::stod(text);
        } catch (...) {
            err_ = "数字格式错误：" + text;
            return;
        }
        emit(Op::Num, v);
    }

    void parse_ident() {
        const std::size_t start = p_;
        while (p_ < end_ && (std::isalnum(static_cast<unsigned char>(src_[p_])) || src_[p_] == '_')) {
            ++p_;
        }
        const std::string name(src_.substr(start, p_ - start));

        skip_ws();
        const bool is_call = (p_ < end_ && src_[p_] == '(');
        if (!is_call) {
            const int vi = var_index(name);
            if (vi < 0) {
                err_ = "未知变量：" + name + "（可用 t dt x y vx vy m id）";
                return;
            }
            emit(Op::Var, 0.0, vi);
            return;
        }

        ++p_;  // 吃掉 '('
        // 只负责"吃掉逗号分隔符"。**不能再 parse_expr()** ——
        // 调用方已经在每个参数前解析过一次；这里再解析一遍会导致
        // 参数被读两次、多参数函数恒报"需要 N 个参数"（实测 clamp 即如此）。
        auto arg = [&]() { return eat(','); };
        auto op1 = [&](Op o) {
            // 一元函数：只允许一个参数
            parse_expr();
            if (!eat(')')) { err_ = name + " 需要 1 个参数"; return false; }
            emit(o);
            return true;
        };

        if (name == "sin") { op1(Op::Sin); return; }
        if (name == "cos") { op1(Op::Cos); return; }
        if (name == "tan") { op1(Op::Tan); return; }
        if (name == "sqrt") { op1(Op::Sqrt); return; }
        if (name == "abs") { op1(Op::Abs); return; }
        if (name == "exp") { op1(Op::Exp); return; }
        if (name == "log") { op1(Op::Log); return; }
        if (name == "min" || name == "max") {
            parse_expr();
            if (!arg()) { err_ = name + " 需要 2 个参数"; return; }
            parse_expr();
            if (!eat(')')) { err_ = name + " 需要 2 个参数"; return; }
            emit(name == "min" ? Op::Min : Op::Max);
            return;
        }
        if (name == "pow") {
            parse_expr();
            if (!arg()) { err_ = "pow 需要 2 个参数"; return; }
            parse_expr();
            if (!eat(')')) { err_ = "pow 需要 2 个参数"; return; }
            emit(Op::Pow);
            return;
        }
        if (name == "clamp") {
            parse_expr();
            if (!arg()) { err_ = "clamp 需要 3 个参数"; return; }
            parse_expr();
            if (!arg()) { err_ = "clamp 需要 3 个参数"; return; }
            parse_expr();
            if (!eat(')')) { err_ = "clamp 需要 3 个参数"; return; }
            emit(Op::Clamp);
            return;
        }
        err_ = "未知函数：" + name + "（可用 sin cos tan sqrt abs exp log min max pow clamp）";
    }

    std::string src_;
    std::size_t p_ = 0;
    std::size_t end_ = 0;
    std::string err_;
    std::vector<Instr> code_;
};

/** 目标选择：全选 / 按形状 / 按 id。 */
enum class TargetKind { All, Shape, Id };

/** 力的类型。 */
enum class RuleKind {
    Constant,  ///< 恒定力（含 0，用来"抵消重力"这类）
    Expr,      ///< F = (ex, ey)，每步按变量求值
    Drag,      ///< F = -k·v（线性阻尼），最常用的"空气阻力"
};

struct Rule {
    TargetKind target = TargetKind::All;
    int shape = 0;   ///< 目标为 Shape 时：0 圆 / 1 方 / 2 三角
    int body_id = 0; ///< 目标为 Id 时
    RuleKind kind = RuleKind::Constant;
    double fx = 0.0;
    double fy = 0.0;
    double k = 0.0;
    Expression ex;
    Expression ey;
    std::string err;  ///< 编译/求值错误（中文），非空表示该规则不可用
};

}  // namespace mf::force
