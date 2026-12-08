// Мини-язык: числа, строки, bool, null, структуры, типы (проверяются при выполнении),
// функции, if/else, while, for, break/continue, return, print.
// Сборка: g++ -std=c++17 -O2 interp.cpp -o interp
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

// ======================= Токены =======================
enum class Tok {
    Num, Str, Bool, Ident,
    Fn, Let, Return, If, Else, While, For, Break, Continue, Print, Struct, Null,
    Plus, Minus, Star, Slash, Percent,
    Assign, Eq, Ne, Lt, Le, Gt, Ge, Not, And, Or,
    LParen, RParen, LBrace, RBrace, Comma, Semi, Colon, Dot, Question, End
};

struct Token {
    Tok type;
    double value = 0;     // для Num и Bool
    std::string text;     // для Ident и Str (уже с раскрытыми \n и т.п.)
    int line = 1;
};

[[noreturn]] void fail(int line, const std::string& msg) {
    throw std::runtime_error("строка " + std::to_string(line) + ": " + msg);
}

std::vector<Token> tokenize(const std::string& s) {
    static const std::unordered_map<std::string, Tok> keywords = {
        {"fn", Tok::Fn},       {"let", Tok::Let},     {"return", Tok::Return},
        {"if", Tok::If},       {"else", Tok::Else},   {"while", Tok::While},
        {"for", Tok::For},     {"break", Tok::Break}, {"continue", Tok::Continue},
        {"print", Tok::Print}, {"struct", Tok::Struct}, {"null", Tok::Null},
    };

    std::vector<Token> out;
    int line = 1;
    size_t i = 0;
    auto add = [&](Tok t) { out.push_back({t, 0, "", line}); };

    while (i < s.size()) {
        unsigned char c = s[i];

        if (c == '\n') { line++; i++; continue; }
        if (std::isspace(c)) { i++; continue; }

        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {   // комментарий
            while (i < s.size() && s[i] != '\n') i++;
            continue;
        }

        // ---- строки: "..." или '...' с escape-последовательностями ----
        if (c == '"' || c == '\'') {
            char quote = (char)c;
            int startLine = line;
            std::string val;
            bool closed = false;
            i++;
            while (i < s.size()) {
                char ch = s[i];
                if (ch == quote) { closed = true; i++; break; }
                if (ch == '\\') {
                    if (i + 1 >= s.size()) break;
                    char e = s[i + 1];
                    switch (e) {
                        case 'n':  val += '\n'; break;
                        case 't':  val += '\t'; break;
                        case 'r':  val += '\r'; break;
                        case '0':  val += '\0'; break;
                        case '\\': val += '\\'; break;
                        case '\'': val += '\''; break;
                        case '"':  val += '"';  break;
                        default: fail(line, std::string("неизвестная escape-последовательность '\\") + e + "'");
                    }
                    i += 2;
                    continue;
                }
                if (ch == '\n') line++;
                val += ch;
                i++;
            }
            if (!closed) fail(startLine, "незакрытая строка");
            out.push_back({Tok::Str, 0, val, startLine});
            continue;
        }

        if (std::isdigit(c)) {
            size_t n;
            out.push_back({Tok::Num, std::stod(s.substr(i), &n), "", line});
            i += n;
            continue;
        }

        if (std::isalpha(c) || c == '_') {
            size_t j = i;
            while (j < s.size() && (std::isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
            std::string w = s.substr(i, j - i);
            i = j;
            if (w == "true")       out.push_back({Tok::Bool, 1, "", line});
            else if (w == "false") out.push_back({Tok::Bool, 0, "", line});
            else if (auto it = keywords.find(w); it != keywords.end()) add(it->second);
            else out.push_back({Tok::Ident, 0, w, line});
            continue;
        }

        char n = (i + 1 < s.size()) ? s[i + 1] : '\0';
        auto two = [&](Tok t) { add(t); i += 2; };
        auto one = [&](Tok t) { add(t); i += 1; };

        switch (c) {
            case '+': one(Tok::Plus); break;
            case '-': one(Tok::Minus); break;
            case '*': one(Tok::Star); break;
            case '/': one(Tok::Slash); break;
            case '%': one(Tok::Percent); break;
            case '(': one(Tok::LParen); break;
            case ')': one(Tok::RParen); break;
            case '{': one(Tok::LBrace); break;
            case '}': one(Tok::RBrace); break;
            case ',': one(Tok::Comma); break;
            case ';': one(Tok::Semi); break;
            case ':': one(Tok::Colon); break;
            case '.': one(Tok::Dot); break;
            case '?': one(Tok::Question); break;
            case '=': if (n == '=') two(Tok::Eq);  else one(Tok::Assign); break;
            case '!': if (n == '=') two(Tok::Ne);  else one(Tok::Not);    break;
            case '<': if (n == '=') two(Tok::Le);  else one(Tok::Lt);     break;
            case '>': if (n == '=') two(Tok::Ge);  else one(Tok::Gt);     break;
            case '&': if (n == '&') two(Tok::And); else fail(line, "ожидалось '&&'"); break;
            case '|': if (n == '|') two(Tok::Or);  else fail(line, "ожидалось '||'"); break;
            default:  fail(line, std::string("неизвестный символ '") + (char)c + "'");
        }
    }
    add(Tok::End);
    return out;
}

// ======================= Значения и типы =======================
struct StructDecl;
struct FuncDecl;
struct StructObj;

struct Null {};
using StructPtr = std::shared_ptr<StructObj>;
// Значение времени выполнения: ровно один из пяти видов
using Value = std::variant<Null, double, bool, std::string, StructPtr>;

// Явные конструкторы: variant<..., bool, std::string> легко ловит "abc" как bool
inline Value mkNum(double d)      { return Value(std::in_place_type<double>, d); }
inline Value mkBool(bool b)       { return Value(std::in_place_type<bool>, b); }
inline Value mkStr(std::string s) { return Value(std::in_place_type<std::string>, std::move(s)); }
inline Value mkStruct(StructPtr p){ return Value(std::in_place_type<StructPtr>, std::move(p)); }

// Структура — ссылочный тип: let b = a; даёт два имени для одного объекта
struct StructObj {
    const StructDecl* def = nullptr;
    std::unordered_map<std::string, Value> fields;
};

// Аннотация типа: num, bool, str, any, void, ИмяСтруктуры; суффикс ? разрешает null
struct TypeRef {
    std::string name;
    bool nullable = false;
    bool present = false;   // false = аннотации не было (динамический тип)
};
inline std::string typeStr(const TypeRef& t) { return t.name + (t.nullable ? "?" : ""); }

struct Param    { std::string name; TypeRef type; };
struct FieldDef { std::string name; TypeRef type; };

// Реализации ниже, после StructDecl
std::string typeName(const Value& v);
std::string display(const Value& v, bool quoted = false, int depth = 0);

std::string fmt(double v) {
    if (v == std::floor(v) && std::fabs(v) < 1e15) return std::to_string((long long)v);
    std::ostringstream o;
    o << v;
    return o.str();
}

bool truthy(const Value& v) {
    if (auto* b = std::get_if<bool>(&v)) return *b;
    if (auto* d = std::get_if<double>(&v)) return *d != 0;
    if (auto* s = std::get_if<std::string>(&v)) return !s->empty();
    if (std::holds_alternative<Null>(v)) return false;
    return true;
}

bool valuesEqual(const Value& a, const Value& b) {
    if (a.index() != b.index()) return false;     // значения разных типов никогда не равны
    if (auto* x = std::get_if<double>(&a)) return *x == std::get<double>(b);
    if (auto* x = std::get_if<bool>(&a)) return *x == std::get<bool>(b);
    if (auto* x = std::get_if<std::string>(&a)) return *x == std::get<std::string>(b);
    if (auto* x = std::get_if<StructPtr>(&a)) return *x == std::get<StructPtr>(b);  // тот же объект
    return true;  // null == null
}

// ======================= Окружение =======================
struct Interp {
    std::unordered_map<std::string, const FuncDecl*> funcs;
    std::unordered_map<std::string, const StructDecl*> structs;
    int depth = 0;
    static constexpr int MaxDepth = 500;
};

struct Var { Value value; TypeRef type; };

struct Env {
    std::unordered_map<std::string, Var> vars;
    Env* parent;
    Interp& interp;

    Env(Interp& in, Env* p = nullptr) : parent(p), interp(in) {}

    Var* find(const std::string& name) {
        for (Env* e = this; e; e = e->parent) {
            auto it = e->vars.find(name);
            if (it != e->vars.end()) return &it->second;
        }
        return nullptr;
    }
    bool define(const std::string& name, Value v, TypeRef t) {
        if (vars.count(name)) return false;
        vars[name] = Var{std::move(v), std::move(t)};
        return true;
    }
};

// Проверка значения на соответствие аннотации
void checkType(const TypeRef& t, const Value& v, Interp& in, int line, const std::string& what);

// ======================= AST: выражения =======================
struct Expr {
    int line = 0;
    virtual ~Expr() = default;
    virtual Value eval(Env&) const = 0;
};
using ExprPtr = std::unique_ptr<Expr>;

template <class T, class... A>
std::unique_ptr<T> mk(int line, A&&... a) {
    auto p = std::make_unique<T>(std::forward<A>(a)...);
    p->line = line;
    return p;
}

struct LiteralExpr : Expr {
    Value value;
    explicit LiteralExpr(Value v) : value(std::move(v)) {}
    Value eval(Env&) const override { return value; }
};

struct VarExpr : Expr {
    std::string name;
    explicit VarExpr(std::string n) : name(std::move(n)) {}
    Value eval(Env& env) const override {
        Var* p = env.find(name);
        if (!p) fail(line, "неизвестная переменная: " + name);
        return p->value;
    }
};

struct AssignExpr : Expr {
    std::string name;
    ExprPtr value;
    AssignExpr(std::string n, ExprPtr v) : name(std::move(n)), value(std::move(v)) {}
    Value eval(Env& env) const override {
        Value v = value->eval(env);
        Var* p = env.find(name);
        if (!p) fail(line, "присваивание необъявленной переменной: " + name + " (используйте let)");
        checkType(p->type, v, env.interp, line, "присваивание переменной '" + name + "'");
        p->value = v;
        return v;
    }
};

struct FieldExpr : Expr {            // obj.field
    ExprPtr object;
    std::string field;
    FieldExpr(ExprPtr o, std::string f) : object(std::move(o)), field(std::move(f)) {}
    Value eval(Env& env) const override {
        Value o = object->eval(env);
        auto* sp = std::get_if<StructPtr>(&o);
        if (!sp) fail(line, "обращение к полю '" + field + "' у значения типа " + typeName(o));
        auto it = (*sp)->fields.find(field);
        if (it == (*sp)->fields.end())
            fail(line, "у структуры " + typeName(o) + " нет поля '" + field + "'");
        return it->second;
    }
};

struct FieldAssignExpr : Expr {      // obj.field = value
    ExprPtr object;
    std::string field;
    ExprPtr value;
    FieldAssignExpr(ExprPtr o, std::string f, ExprPtr v)
        : object(std::move(o)), field(std::move(f)), value(std::move(v)) {}
    Value eval(Env& env) const override;
};

struct StructLitExpr : Expr {        // Point { x: 1, y: 2 }
    std::string typeName;
    std::vector<std::pair<std::string, ExprPtr>> inits;
    Value eval(Env& env) const override;
};

struct UnaryExpr : Expr {
    Tok op;
    ExprPtr operand;
    UnaryExpr(Tok o, ExprPtr e) : op(o), operand(std::move(e)) {}
    Value eval(Env& env) const override {
        Value v = operand->eval(env);
        if (op == Tok::Not) return mkBool(!truthy(v));
        auto* d = std::get_if<double>(&v);
        if (!d) fail(line, "унарный '-' не применим к типу " + typeName(v));
        return mkNum(-*d);
    }
};

const char* opText(Tok t) {
    switch (t) {
        case Tok::Plus: return "+";   case Tok::Minus: return "-";
        case Tok::Star: return "*";   case Tok::Slash: return "/";
        case Tok::Percent: return "%";
        case Tok::Lt: return "<";     case Tok::Le: return "<=";
        case Tok::Gt: return ">";     case Tok::Ge: return ">=";
        default: return "?";
    }
}

struct BinExpr : Expr {
    Tok op;
    ExprPtr left, right;
    BinExpr(Tok o, ExprPtr l, ExprPtr r) : op(o), left(std::move(l)), right(std::move(r)) {}

    Value eval(Env& env) const override {
        if (op == Tok::And) return mkBool(truthy(left->eval(env)) && truthy(right->eval(env)));
        if (op == Tok::Or)  return mkBool(truthy(left->eval(env)) || truthy(right->eval(env)));

        Value a = left->eval(env), b = right->eval(env);
        if (op == Tok::Eq) return mkBool(valuesEqual(a, b));
        if (op == Tok::Ne) return mkBool(!valuesEqual(a, b));

        auto* na = std::get_if<double>(&a);      auto* nb = std::get_if<double>(&b);
        auto* sa = std::get_if<std::string>(&a); auto* sb = std::get_if<std::string>(&b);

        if (na && nb) {
            switch (op) {
                case Tok::Plus:  return mkNum(*na + *nb);
                case Tok::Minus: return mkNum(*na - *nb);
                case Tok::Star:  return mkNum(*na * *nb);
                case Tok::Slash:
                    if (*nb == 0) fail(line, "деление на ноль");
                    return mkNum(*na / *nb);
                case Tok::Percent:
                    if (*nb == 0) fail(line, "остаток от деления на ноль");
                    return mkNum(std::fmod(*na, *nb));
                case Tok::Lt: return mkBool(*na <  *nb);
                case Tok::Le: return mkBool(*na <= *nb);
                case Tok::Gt: return mkBool(*na >  *nb);
                case Tok::Ge: return mkBool(*na >= *nb);
                default: break;
            }
        } else if (sa && sb) {
            switch (op) {
                case Tok::Plus: return mkStr(*sa + *sb);   // конкатенация
                case Tok::Lt: return mkBool(*sa <  *sb);   // лексикографически
                case Tok::Le: return mkBool(*sa <= *sb);
                case Tok::Gt: return mkBool(*sa >  *sb);
                case Tok::Ge: return mkBool(*sa >= *sb);
                default: break;
            }
        }
        std::string hint = (op == Tok::Plus && (sa || sb)) ? " (приведите число через str())" : "";
        fail(line, std::string("оператор '") + opText(op) + "' не применим к " +
                   typeName(a) + " и " + typeName(b) + hint);
    }
};

struct CallExpr : Expr {
    std::string name;
    std::vector<ExprPtr> args;
    CallExpr(std::string n, std::vector<ExprPtr> a) : name(std::move(n)), args(std::move(a)) {}
    Value eval(Env& env) const override;
};

// ======================= AST: инструкции =======================
enum class Flow { Normal, Return, Break, Continue };

struct ExecResult {
    Flow flow = Flow::Normal;
    Value value;
};

struct Stmt {
    int line = 0;
    virtual ~Stmt() = default;
    virtual ExecResult exec(Env&) const = 0;
    virtual bool isDecl() const { return false; }   // fn / struct поднимаются в начало блока
};
using StmtPtr = std::unique_ptr<Stmt>;

struct BlockStmt : Stmt {
    std::vector<StmtPtr> stmts;
    ExecResult exec(Env& env) const override {
        Env scope(env.interp, &env);
        // Объявления функций и структур действуют во всём блоке, даже выше своей строки
        for (auto& s : stmts) if (s->isDecl()) s->exec(scope);
        for (auto& s : stmts) {
            if (s->isDecl()) continue;
            ExecResult r = s->exec(scope);
            if (r.flow != Flow::Normal) return r;
        }
        return {};
    }
};

struct LetStmt : Stmt {
    std::string name;
    TypeRef type;
    ExprPtr init;
    LetStmt(std::string n, TypeRef t, ExprPtr e) : name(std::move(n)), type(std::move(t)), init(std::move(e)) {}
    ExecResult exec(Env& env) const override {
        Value v = init->eval(env);
        checkType(type, v, env.interp, line, "переменная '" + name + "'");
        if (!env.define(name, v, type))
            fail(line, "переменная '" + name + "' уже объявлена в этой области");
        return {};
    }
};

struct ExprStmt : Stmt {
    ExprPtr expr;
    explicit ExprStmt(ExprPtr e) : expr(std::move(e)) {}
    ExecResult exec(Env& env) const override { expr->eval(env); return {}; }
};

struct PrintStmt : Stmt {
    ExprPtr expr;
    explicit PrintStmt(ExprPtr e) : expr(std::move(e)) {}
    ExecResult exec(Env& env) const override {
        std::cout << display(expr->eval(env)) << "\n";
        return {};
    }
};

struct ReturnStmt : Stmt {
    ExprPtr expr;   // nullptr для "return;"
    explicit ReturnStmt(ExprPtr e) : expr(std::move(e)) {}
    ExecResult exec(Env& env) const override {
        return {Flow::Return, expr ? expr->eval(env) : Value()};
    }
};

struct BreakStmt : Stmt {
    ExecResult exec(Env&) const override { return {Flow::Break, Value()}; }
};
struct ContinueStmt : Stmt {
    ExecResult exec(Env&) const override { return {Flow::Continue, Value()}; }
};

struct IfStmt : Stmt {
    ExprPtr cond;
    StmtPtr thenBranch, elseBranch;
    ExecResult exec(Env& env) const override {
        if (truthy(cond->eval(env))) return thenBranch->exec(env);
        if (elseBranch) return elseBranch->exec(env);
        return {};
    }
};

struct WhileStmt : Stmt {
    ExprPtr cond;
    StmtPtr body;
    ExecResult exec(Env& env) const override {
        while (truthy(cond->eval(env))) {
            ExecResult r = body->exec(env);
            if (r.flow == Flow::Break) break;
            if (r.flow == Flow::Return) return r;
        }
        return {};
    }
};

struct ForStmt : Stmt {
    StmtPtr init;
    ExprPtr cond, step;
    StmtPtr body;
    ExecResult exec(Env& env) const override {
        Env scope(env.interp, &env);
        if (init) init->exec(scope);
        while (!cond || truthy(cond->eval(scope))) {
            ExecResult r = body->exec(scope);
            if (r.flow == Flow::Break) break;
            if (r.flow == Flow::Return) return r;
            if (step) step->eval(scope);
        }
        return {};
    }
};

struct StructDecl : Stmt {
    std::string name;
    std::vector<FieldDef> fields;
    const FieldDef* find(const std::string& n) const {
        for (auto& f : fields) if (f.name == n) return &f;
        return nullptr;
    }
    bool isDecl() const override { return true; }
    ExecResult exec(Env& env) const override { env.interp.structs[name] = this; return {}; }
};

struct FuncDecl : Stmt {
    std::string name;
    std::vector<Param> params;
    TypeRef ret;
    std::unique_ptr<BlockStmt> body;
    bool isDecl() const override { return true; }
    ExecResult exec(Env& env) const override { env.interp.funcs[name] = this; return {}; }
};

// ======================= Реализации, которым нужны полные типы =======================
std::string typeName(const Value& v) {
    if (std::holds_alternative<Null>(v)) return "null";
    if (std::holds_alternative<double>(v)) return "num";
    if (std::holds_alternative<bool>(v)) return "bool";
    if (std::holds_alternative<std::string>(v)) return "str";
    return std::get<StructPtr>(v)->def->name;
}

std::string display(const Value& v, bool quoted, int depth) {
    if (std::holds_alternative<Null>(v)) return "null";
    if (auto* d = std::get_if<double>(&v)) return fmt(*d);
    if (auto* b = std::get_if<bool>(&v)) return *b ? "true" : "false";
    if (auto* s = std::get_if<std::string>(&v)) {
        if (!quoted) return *s;
        std::string o = "\"";
        for (char c : *s) {
            switch (c) {
                case '\n': o += "\\n"; break;
                case '\t': o += "\\t"; break;
                case '"':  o += "\\\""; break;
                case '\\': o += "\\\\"; break;
                default:   o += c;
            }
        }
        return o + "\"";
    }
    const StructPtr& p = std::get<StructPtr>(v);
    if (depth >= 4) return p->def->name + " { ... }";
    if (p->def->fields.empty()) return p->def->name + " {}";
    std::string o = p->def->name + " { ";
    bool first = true;
    for (auto& f : p->def->fields) {
        if (!first) o += ", ";
        first = false;
        o += f.name + ": " + display(p->fields.at(f.name), true, depth + 1);
    }
    return o + " }";
}

void checkType(const TypeRef& t, const Value& v, Interp& in, int line, const std::string& what) {
    if (!t.present || t.name == "any") return;

    bool builtin = t.name == "num" || t.name == "bool" || t.name == "str" || t.name == "void";
    if (!builtin && !in.structs.count(t.name)) fail(line, "неизвестный тип '" + t.name + "'");

    bool isNull = std::holds_alternative<Null>(v);
    bool ok;
    if (t.name == "void")      ok = isNull;
    else if (isNull)           ok = t.nullable;
    else if (t.name == "num")  ok = std::holds_alternative<double>(v);
    else if (t.name == "bool") ok = std::holds_alternative<bool>(v);
    else if (t.name == "str")  ok = std::holds_alternative<std::string>(v);
    else {
        auto* sp = std::get_if<StructPtr>(&v);
        ok = sp && (*sp)->def->name == t.name;
    }
    if (!ok) fail(line, what + ": ожидался тип " + typeStr(t) + ", получен " + typeName(v));
}

Value FieldAssignExpr::eval(Env& env) const {
    Value o = object->eval(env);
    auto* sp = std::get_if<StructPtr>(&o);
    if (!sp) fail(line, "присваивание полю '" + field + "' у значения типа " + typeName(o));
    StructObj& obj = **sp;
    const FieldDef* fd = obj.def->find(field);
    if (!fd) fail(line, "у структуры " + obj.def->name + " нет поля '" + field + "'");
    Value v = value->eval(env);
    checkType(fd->type, v, env.interp, line, "поле '" + obj.def->name + "." + field + "'");
    obj.fields[field] = v;
    return v;
}

Value StructLitExpr::eval(Env& env) const {
    auto it = env.interp.structs.find(typeName);
    if (it == env.interp.structs.end()) fail(line, "неизвестная структура: " + typeName);
    const StructDecl* def = it->second;

    auto obj = std::make_shared<StructObj>();
    obj->def = def;
    for (auto& [fname, fexpr] : inits) {
        const FieldDef* fd = def->find(fname);
        if (!fd) fail(line, "у структуры " + typeName + " нет поля '" + fname + "'");
        if (obj->fields.count(fname)) fail(line, "поле '" + fname + "' указано дважды");
        Value v = fexpr->eval(env);
        checkType(fd->type, v, env.interp, line, "поле '" + typeName + "." + fname + "'");
        obj->fields[fname] = v;
    }
    for (auto& f : def->fields)
        if (!obj->fields.count(f.name))
            fail(line, "не указано поле '" + f.name + "' структуры " + typeName);
    return mkStruct(obj);
}

// Встроенные функции: len, str, num, typeof, substr
bool callBuiltin(const std::string& n, std::vector<Value>& a, int line, Value& out) {
    auto arity = [&](size_t k) {
        if (a.size() != k) fail(line, n + "() ожидает аргументов: " + std::to_string(k));
    };
    if (n == "len") {
        arity(1);
        auto* s = std::get_if<std::string>(&a[0]);
        if (!s) fail(line, "len() ожидает str, получен " + typeName(a[0]));
        out = mkNum((double)s->size());   // длина в байтах (UTF-8: кириллица = 2 байта)
        return true;
    }
    if (n == "str")    { arity(1); out = mkStr(display(a[0])); return true; }
    if (n == "typeof") { arity(1); out = mkStr(typeName(a[0])); return true; }
    if (n == "num") {
        arity(1);
        if (std::holds_alternative<double>(a[0])) { out = a[0]; return true; }
        if (auto* b = std::get_if<bool>(&a[0])) { out = mkNum(*b ? 1 : 0); return true; }
        if (auto* s = std::get_if<std::string>(&a[0])) {
            size_t used = 0;
            double d = 0;
            bool ok = true;
            try { d = std::stod(*s, &used); } catch (const std::exception&) { ok = false; }
            if (!ok || used != s->size()) fail(line, "не удалось преобразовать \"" + *s + "\" в num");
            out = mkNum(d);
            return true;
        }
        fail(line, "num() не применима к типу " + typeName(a[0]));
    }
    if (n == "substr") {
        arity(3);
        auto* s = std::get_if<std::string>(&a[0]);
        auto* st = std::get_if<double>(&a[1]);
        auto* cnt = std::get_if<double>(&a[2]);
        if (!s || !st || !cnt) fail(line, "substr(str, num, num)");
        if (*st < 0 || *st > (double)s->size()) fail(line, "substr: начало вне строки");
        out = mkStr(s->substr((size_t)*st, *cnt < 0 ? 0 : (size_t)*cnt));
        return true;
    }
    return false;
}

Value CallExpr::eval(Env& env) const {
    std::vector<Value> vals;                       // аргументы считаются в окружении вызывающего
    for (auto& a : args) vals.push_back(a->eval(env));

    Value result;
    if (callBuiltin(name, vals, line, result)) return result;

    auto it = env.interp.funcs.find(name);
    if (it == env.interp.funcs.end()) fail(line, "неизвестная функция: " + name);
    const FuncDecl* f = it->second;
    if (vals.size() != f->params.size())
        fail(line, "функция " + name + " ожидает аргументов: " + std::to_string(f->params.size()) +
                   ", передано: " + std::to_string(vals.size()));

    struct DepthGuard {
        Interp& in;
        int line;
        DepthGuard(Interp& i, int l) : in(i), line(l) {
            if (++in.depth > Interp::MaxDepth) { --in.depth; fail(line, "слишком глубокая рекурсия"); }
        }
        ~DepthGuard() { --in.depth; }
    } guard(env.interp, line);

    Env local(env.interp, nullptr);                // функция не видит переменные вызывающего
    for (size_t i = 0; i < vals.size(); i++) {
        const Param& p = f->params[i];
        checkType(p.type, vals[i], env.interp, line, "аргумент '" + p.name + "' функции " + name);
        if (!local.define(p.name, vals[i], p.type)) fail(f->line, "повторяющийся параметр '" + p.name + "'");
    }

    ExecResult r = f->body->exec(local);
    if (r.flow == Flow::Break || r.flow == Flow::Continue)
        fail(line, "break/continue вне цикла в функции " + name);
    Value ret = (r.flow == Flow::Return) ? r.value : Value();   // нет return -> null
    checkType(f->ret, ret, env.interp, line, "результат функции " + name);
    return ret;
}

// ======================= Парсер =======================
class Parser {
    std::vector<Token> toks;
    size_t pos = 0;

    const Token& peek(size_t off = 0) const { return toks[std::min(pos + off, toks.size() - 1)]; }
    Token next() { return toks[pos++]; }
    bool check(Tok t) const { return peek().type == t; }
    bool match(Tok t) { if (check(t)) { pos++; return true; } return false; }
    Token expect(Tok t, const char* msg) {
        if (!check(t)) fail(peek().line, msg);
        return next();
    }
    bool matchAny(std::initializer_list<Tok> ops) const {
        return std::find(ops.begin(), ops.end(), peek().type) != ops.end();
    }

    ExprPtr binary(std::initializer_list<Tok> ops, ExprPtr (Parser::*sub)()) {
        ExprPtr left = (this->*sub)();
        while (matchAny(ops)) {
            Token op = next();
            ExprPtr right = (this->*sub)();
            left = mk<BinExpr>(op.line, op.type, std::move(left), std::move(right));
        }
        return left;
    }

    TypeRef type() {                       // IDENT '?'?
        Token t = expect(Tok::Ident, "ожидалось имя типа");
        TypeRef r;
        r.name = t.text;
        r.present = true;
        r.nullable = match(Tok::Question);
        return r;
    }

    // ---- выражения ----
    ExprPtr expr() {
        int line = peek().line;
        ExprPtr left = logicOr();
        if (match(Tok::Assign)) {
            ExprPtr value = expr();        // правоассоциативно
            if (auto* v = dynamic_cast<VarExpr*>(left.get()))
                return mk<AssignExpr>(line, v->name, std::move(value));
            if (auto* f = dynamic_cast<FieldExpr*>(left.get()))
                return mk<FieldAssignExpr>(line, std::move(f->object), f->field, std::move(value));
            fail(line, "слева от '=' должна быть переменная или поле");
        }
        return left;
    }
    ExprPtr logicOr()    { return binary({Tok::Or},  &Parser::logicAnd); }
    ExprPtr logicAnd()   { return binary({Tok::And}, &Parser::equality); }
    ExprPtr equality()   { return binary({Tok::Eq, Tok::Ne}, &Parser::comparison); }
    ExprPtr comparison() { return binary({Tok::Lt, Tok::Le, Tok::Gt, Tok::Ge}, &Parser::term); }
    ExprPtr term()       { return binary({Tok::Plus, Tok::Minus}, &Parser::factor); }
    ExprPtr factor()     { return binary({Tok::Star, Tok::Slash, Tok::Percent}, &Parser::unary); }

    ExprPtr unary() {
        if (matchAny({Tok::Minus, Tok::Not})) {
            Token op = next();
            return mk<UnaryExpr>(op.line, op.type, unary());
        }
        return postfix();
    }

    ExprPtr postfix() {                    // a.b.c
        ExprPtr e = primary();
        while (check(Tok::Dot)) {
            int line = next().line;
            Token f = expect(Tok::Ident, "ожидалось имя поля после '.'");
            e = mk<FieldExpr>(line, std::move(e), f.text);
        }
        return e;
    }

    ExprPtr primary() {
        Token t = next();
        switch (t.type) {
            case Tok::Num:  return mk<LiteralExpr>(t.line, mkNum(t.value));
            case Tok::Str:  return mk<LiteralExpr>(t.line, mkStr(t.text));
            case Tok::Bool: return mk<LiteralExpr>(t.line, mkBool(t.value != 0));
            case Tok::Null: return mk<LiteralExpr>(t.line, Value());
            case Tok::LParen: {
                ExprPtr inner = expr();
                expect(Tok::RParen, "ожидалась ')'");
                return inner;
            }
            case Tok::Ident: {
                if (match(Tok::LParen)) {                      // вызов функции
                    std::vector<ExprPtr> args;
                    if (!check(Tok::RParen)) {
                        do { args.push_back(expr()); } while (match(Tok::Comma));
                    }
                    expect(Tok::RParen, "ожидалась ')' после аргументов");
                    return mk<CallExpr>(t.line, t.text, std::move(args));
                }
                // Литерал структуры: Имя { поле: ... } или Имя {}.
                // Смотрим на 2 токена вперёд, чтобы не спутать с блоком.
                if (check(Tok::LBrace) &&
                    ((peek(1).type == Tok::Ident && peek(2).type == Tok::Colon) ||
                     peek(1).type == Tok::RBrace)) {
                    next();  // '{'
                    auto lit = mk<StructLitExpr>(t.line);
                    lit->typeName = t.text;
                    while (!check(Tok::RBrace)) {
                        std::string fname = expect(Tok::Ident, "ожидалось имя поля").text;
                        expect(Tok::Colon, "ожидалось ':' после имени поля");
                        lit->inits.emplace_back(fname, expr());
                        if (!match(Tok::Comma)) break;
                    }
                    expect(Tok::RBrace, "ожидалась '}'");
                    return lit;
                }
                return mk<VarExpr>(t.line, t.text);
            }
            default:
                fail(t.line, "неожиданный токен в выражении");
        }
    }

    // ---- инструкции ----
    std::unique_ptr<BlockStmt> block() {
        int line = expect(Tok::LBrace, "ожидалась '{'").line;
        auto b = mk<BlockStmt>(line);
        while (!check(Tok::RBrace) && !check(Tok::End)) b->stmts.push_back(statement());
        expect(Tok::RBrace, "ожидалась '}'");
        return b;
    }

    StmtPtr letStatement(int line) {       // 'let' уже съеден; съедает и ';'
        std::string name = expect(Tok::Ident, "ожидалось имя переменной").text;
        TypeRef t;
        if (match(Tok::Colon)) t = type();
        expect(Tok::Assign, "ожидалось '='");
        ExprPtr init = expr();
        expect(Tok::Semi, "ожидалась ';'");
        return mk<LetStmt>(line, name, t, std::move(init));
    }

    StmtPtr statement() {
        int line = peek().line;
        if (check(Tok::LBrace)) return block();

        if (match(Tok::Struct)) {
            auto d = mk<StructDecl>(line);
            d->name = expect(Tok::Ident, "ожидалось имя структуры").text;
            expect(Tok::LBrace, "ожидалась '{'");
            while (!check(Tok::RBrace)) {
                FieldDef f;
                f.name = expect(Tok::Ident, "ожидалось имя поля").text;
                expect(Tok::Colon, "ожидался ':' и тип поля");
                f.type = type();
                if (d->find(f.name)) fail(line, "поле '" + f.name + "' объявлено дважды");
                d->fields.push_back(f);
                if (!match(Tok::Comma)) break;
            }
            expect(Tok::RBrace, "ожидалась '}'");
            return d;
        }

        if (match(Tok::Fn)) {
            auto f = mk<FuncDecl>(line);
            f->name = expect(Tok::Ident, "ожидалось имя функции").text;
            expect(Tok::LParen, "ожидалась '('");
            if (!check(Tok::RParen)) {
                do {
                    Param p;
                    p.name = expect(Tok::Ident, "ожидалось имя параметра").text;
                    if (match(Tok::Colon)) p.type = type();
                    f->params.push_back(p);
                } while (match(Tok::Comma));
            }
            expect(Tok::RParen, "ожидалась ')'");
            if (match(Tok::Colon)) f->ret = type();
            f->body = block();
            return f;
        }

        if (match(Tok::Let)) return letStatement(line);

        if (match(Tok::Return)) {
            ExprPtr e;
            if (!check(Tok::Semi)) e = expr();
            expect(Tok::Semi, "ожидалась ';'");
            return mk<ReturnStmt>(line, std::move(e));
        }
        if (match(Tok::Print)) {
            ExprPtr e = expr();
            expect(Tok::Semi, "ожидалась ';'");
            return mk<PrintStmt>(line, std::move(e));
        }
        if (match(Tok::Break))    { expect(Tok::Semi, "ожидалась ';'"); return mk<BreakStmt>(line); }
        if (match(Tok::Continue)) { expect(Tok::Semi, "ожидалась ';'"); return mk<ContinueStmt>(line); }

        if (match(Tok::If)) {
            auto s = mk<IfStmt>(line);
            expect(Tok::LParen, "ожидалась '(' после if");
            s->cond = expr();
            expect(Tok::RParen, "ожидалась ')'");
            s->thenBranch = block();
            if (match(Tok::Else))
                s->elseBranch = check(Tok::If) ? statement() : StmtPtr(block());
            return s;
        }

        if (match(Tok::While)) {
            auto s = mk<WhileStmt>(line);
            expect(Tok::LParen, "ожидалась '(' после while");
            s->cond = expr();
            expect(Tok::RParen, "ожидалась ')'");
            s->body = block();
            return s;
        }

        if (match(Tok::For)) {
            auto s = mk<ForStmt>(line);
            expect(Tok::LParen, "ожидалась '(' после for");
            if (match(Tok::Let)) {
                s->init = letStatement(line);
            } else if (!match(Tok::Semi)) {
                s->init = mk<ExprStmt>(line, expr());
                expect(Tok::Semi, "ожидалась ';'");
            }
            if (!check(Tok::Semi)) s->cond = expr();
            expect(Tok::Semi, "ожидалась ';'");
            if (!check(Tok::RParen)) s->step = expr();
            expect(Tok::RParen, "ожидалась ')'");
            s->body = block();
            return s;
        }

        ExprPtr e = expr();
        expect(Tok::Semi, "ожидалась ';'");
        return mk<ExprStmt>(line, std::move(e));
    }

public:
    explicit Parser(std::vector<Token> t) : toks(std::move(t)) {}

    std::unique_ptr<BlockStmt> parse() {
        auto prog = mk<BlockStmt>(1);
        while (!check(Tok::End)) prog->stmts.push_back(statement());
        return prog;
    }
};

// ======================= main =======================
static const char* DEMO = R"PROG(
struct Point  { x: num, y: num }
struct Person { name: str, age: num, home: Point }
struct Node   { value: num, next: Node? }

fn dist2(a: Point, b: Point): num {
    let dx = a.x - b.x;
    let dy = a.y - b.y;
    return dx * dx + dy * dy;
}

fn greet(p: Person): str {
    return "Hello, " + p.name + "!\n  age: " + str(p.age);
}

fn push(head: Node?, v: num): Node {
    return Node { value: v, next: head };
}

fn sum(head: Node?): num {
    let total = 0;
    let cur: Node? = head;
    while (cur != null) {
        total = total + cur.value;
        cur = cur.next;
    }
    return total;
}

// ---- строки ----
print 'a1 "a2" a3';
print "tab:\t| quote: \" | backslash: \\";
print "apple" < "banana";
print len("hello") + len('');

// ---- структуры ----
let a = Point { x: 0, y: 0 };
let b = Point { x: 3, y: 4 };
print dist2(a, b);
b.x = b.x + 10;
print b;

let alice = Person { name: "Alice", age: 30, home: b };
alice.home.y = 99;            // b тоже изменится: структуры — ссылки
print b.y;
print greet(alice);
print alice;

// ---- связный список ----
let list: Node? = null;
for (let i = 1; i <= 5; i = i + 1) { list = push(list, i); }
print sum(list);

// ---- типы ----
print typeof(1) + " " + typeof("s") + " " + typeof(true) + " " + typeof(null) + " " + typeof(alice);
let s: str? = null;
s = "теперь строка";
print s;
return num("42") + 0.5;
)PROG";

int main(int argc, char** argv) {
    std::string src;
    if (argc > 1) {
        std::ifstream f(argv[1]);
        if (!f) { std::cerr << "не могу открыть " << argv[1] << "\n"; return 1; }
        src.assign(std::istreambuf_iterator<char>(f), {});
    } else {
        src = DEMO;
    }

    try {
        auto program = Parser(tokenize(src)).parse();   // AST должен жить, пока работает программа
        Interp interp;
        Env global(interp);
        ExecResult r = program->exec(global);
        if (r.flow == Flow::Return) std::cout << "=> " << display(r.value, true) << "\n";
        else if (r.flow != Flow::Normal) throw std::runtime_error("break/continue вне цикла");
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << "\n";
        return 1;
    }
}
