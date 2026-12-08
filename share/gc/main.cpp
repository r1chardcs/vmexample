#include <cctype>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

// ---------- Токены ----------
enum class Tok {
    Num, Ident, Fn, Let, Return,
    Plus, Minus, Star, Slash, Assign,
    LParen, RParen, LBrace, RBrace, Comma, Semi, End
};
struct Token { Tok type; double value = 0; std::string text; };

std::vector<Token> tokenize(const std::string& s) {
    std::vector<Token> out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = s[i];
        if (std::isspace(c)) { i++; continue; }

        if (std::isdigit(c)) {
            size_t n;
            out.push_back({Tok::Num, std::stod(s.substr(i), &n)});
            i += n;
            continue;
        }
        if (std::isalpha(c) || c == '_') {
            size_t j = i;
            while (j < s.size() && (std::isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
            std::string w = s.substr(i, j - i);
            i = j;
            if      (w == "fn")     out.push_back({Tok::Fn});
            else if (w == "let")    out.push_back({Tok::Let});
            else if (w == "return") out.push_back({Tok::Return});
            else                    out.push_back({Tok::Ident, 0, w});
            continue;
        }
        switch (c) {
            case '+': out.push_back({Tok::Plus});   break;
            case '-': out.push_back({Tok::Minus});  break;
            case '*': out.push_back({Tok::Star});   break;
            case '/': out.push_back({Tok::Slash});  break;
            case '=': out.push_back({Tok::Assign}); break;
            case '(': out.push_back({Tok::LParen}); break;
            case ')': out.push_back({Tok::RParen}); break;
            case '{': out.push_back({Tok::LBrace}); break;
            case '}': out.push_back({Tok::RBrace}); break;
            case ',': out.push_back({Tok::Comma});  break;
            case ';': out.push_back({Tok::Semi});   break;
            default: throw std::runtime_error(std::string("Неизвестный символ: ") + (char)c);
        }
        i++;
    }
    out.push_back({Tok::End});
    return out;
}

// ---------- Окружение ----------
struct FuncDecl;

struct Interp {                      // глобальное состояние: таблица функций
    std::unordered_map<std::string, const FuncDecl*> funcs;
};

struct Env {                         // локальные переменные одного вызова
    std::unordered_map<std::string, double> vars;
    Interp& interp;
};

// ---------- AST: выражения ----------
struct Expr {
    virtual ~Expr() = default;
    virtual double eval(Env&) const = 0;
};
using ExprPtr = std::unique_ptr<Expr>;

struct NumExpr : Expr {
    double value;
    explicit NumExpr(double v) : value(v) {}
    double eval(Env&) const override { return value; }
};

struct VarExpr : Expr {
    std::string name;
    explicit VarExpr(std::string n) : name(std::move(n)) {}
    double eval(Env& env) const override {
        auto it = env.vars.find(name);
        if (it == env.vars.end()) throw std::runtime_error("Неизвестная переменная: " + name);
        return it->second;
    }
};

struct BinExpr : Expr {
    char op;
    ExprPtr left, right;
    BinExpr(char op, ExprPtr l, ExprPtr r)
        : op(op), left(std::move(l)), right(std::move(r)) {}
    double eval(Env& env) const override {
        double a = left->eval(env), b = right->eval(env);
        switch (op) {
            case '+': return a + b;
            case '-': return a - b;
            case '*': return a * b;
            case '/':
                if (b == 0) throw std::runtime_error("Деление на ноль");
                return a / b;
        }
        throw std::logic_error("Неизвестная операция");
    }
};

struct CallExpr : Expr {
    std::string name;
    std::vector<ExprPtr> args;
    CallExpr(std::string n, std::vector<ExprPtr> a)
        : name(std::move(n)), args(std::move(a)) {}
    double eval(Env& env) const override;   // определим после FuncDecl
};

// ---------- AST: инструкции ----------
struct ExecResult { bool returned = false; double value = 0; };

struct Stmt {
    virtual ~Stmt() = default;
    virtual ExecResult exec(Env&) const = 0;
};
using StmtPtr = std::unique_ptr<Stmt>;

struct BlockStmt : Stmt {
    std::vector<StmtPtr> stmts;
    ExecResult exec(Env& env) const override {
        for (auto& s : stmts) {
            ExecResult r = s->exec(env);
            if (r.returned) return r;       // return «всплывает» наверх
        }
        return {};
    }
};

struct LetStmt : Stmt {
    std::string name;
    ExprPtr init;
    LetStmt(std::string n, ExprPtr e) : name(std::move(n)), init(std::move(e)) {}
    ExecResult exec(Env& env) const override {
        env.vars[name] = init->eval(env);
        return {};
    }
};

struct ReturnStmt : Stmt {
    ExprPtr expr;
    explicit ReturnStmt(ExprPtr e) : expr(std::move(e)) {}
    ExecResult exec(Env& env) const override {
        return {true, expr->eval(env)};
    }
};

struct ExprStmt : Stmt {
    ExprPtr expr;
    explicit ExprStmt(ExprPtr e) : expr(std::move(e)) {}
    ExecResult exec(Env& env) const override {
        expr->eval(env);
        return {};
    }
};

struct FuncDecl : Stmt {
    std::string name;
    std::vector<std::string> params;
    std::unique_ptr<BlockStmt> body;
    ExecResult exec(Env& env) const override {   // объявление = регистрация
        env.interp.funcs[name] = this;
        return {};
    }
};

double CallExpr::eval(Env& env) const {
    auto it = env.interp.funcs.find(name);
    if (it == env.interp.funcs.end())
        throw std::runtime_error("Неизвестная функция: " + name);
    const FuncDecl* f = it->second;
    if (args.size() != f->params.size())
        throw std::runtime_error("Неверное число аргументов в " + name);

    Env local{{}, env.interp};               // новое окружение на каждый вызов
    for (size_t i = 0; i < args.size(); i++)
        local.vars[f->params[i]] = args[i]->eval(env);   // аргументы считаем в окружении вызывающего

    ExecResult r = f->body->exec(local);
    if (!r.returned) throw std::runtime_error("Функция " + name + " не вернула значение");
    return r.value;
}

// ---------- Парсер ----------
class Parser {
    std::vector<Token> toks;
    size_t pos = 0;

    const Token& peek() const { return toks[pos]; }
    Token next() { return toks[pos++]; }
    bool match(Tok t) { if (peek().type == t) { pos++; return true; } return false; }
    Token expect(Tok t, const char* msg) {
        if (peek().type != t) throw std::runtime_error(msg);
        return next();
    }

    // --- выражения ---
    ExprPtr expr() {
        ExprPtr left = term();
        while (peek().type == Tok::Plus || peek().type == Tok::Minus) {
            char op = (next().type == Tok::Plus) ? '+' : '-';
            left = std::make_unique<BinExpr>(op, std::move(left), term());
        }
        return left;
    }
    ExprPtr term() {
        ExprPtr left = factor();
        while (peek().type == Tok::Star || peek().type == Tok::Slash) {
            char op = (next().type == Tok::Star) ? '*' : '/';
            left = std::make_unique<BinExpr>(op, std::move(left), factor());
        }
        return left;
    }
    ExprPtr factor() {
        Token t = next();
        switch (t.type) {
            case Tok::Num:
                return std::make_unique<NumExpr>(t.value);
            case Tok::Minus:
                return std::make_unique<BinExpr>('-', std::make_unique<NumExpr>(0), factor());
            case Tok::LParen: {
                ExprPtr inner = expr();
                expect(Tok::RParen, "Ожидалась ')'");
                return inner;
            }
            case Tok::Ident: {
                if (!match(Tok::LParen))                       // просто переменная
                    return std::make_unique<VarExpr>(t.text);
                std::vector<ExprPtr> args;                      // вызов функции
                if (peek().type != Tok::RParen) {
                    do { args.push_back(expr()); } while (match(Tok::Comma));
                }
                expect(Tok::RParen, "Ожидалась ')' после аргументов");
                return std::make_unique<CallExpr>(t.text, std::move(args));
            }
            default:
                throw std::runtime_error("Неожиданный токен в выражении");
        }
    }

    // --- инструкции ---
    std::unique_ptr<BlockStmt> block() {
        expect(Tok::LBrace, "Ожидалась '{'");
        auto b = std::make_unique<BlockStmt>();
        while (peek().type != Tok::RBrace && peek().type != Tok::End)
            b->stmts.push_back(statement());
        expect(Tok::RBrace, "Ожидалась '}'");
        return b;
    }

    StmtPtr statement() {
        if (match(Tok::Fn)) {
            auto f = std::make_unique<FuncDecl>();
            f->name = expect(Tok::Ident, "Ожидалось имя функции").text;
            expect(Tok::LParen, "Ожидалась '('");
            if (peek().type != Tok::RParen) {
                do { f->params.push_back(expect(Tok::Ident, "Ожидалось имя параметра").text); }
                while (match(Tok::Comma));
            }
            expect(Tok::RParen, "Ожидалась ')'");
            f->body = block();
            return f;
        }
        if (match(Tok::Let)) {
            std::string name = expect(Tok::Ident, "Ожидалось имя переменной").text;
            expect(Tok::Assign, "Ожидалось '='");
            ExprPtr init = expr();
            expect(Tok::Semi, "Ожидалась ';'");
            return std::make_unique<LetStmt>(name, std::move(init));
        }
        if (match(Tok::Return)) {
            ExprPtr e = expr();
            expect(Tok::Semi, "Ожидалась ';'");
            return std::make_unique<ReturnStmt>(std::move(e));
        }
        ExprPtr e = expr();
        expect(Tok::Semi, "Ожидалась ';'");
        return std::make_unique<ExprStmt>(std::move(e));
    }

public:
    explicit Parser(std::vector<Token> t) : toks(std::move(t)) {}

    std::unique_ptr<BlockStmt> parse() {
        auto prog = std::make_unique<BlockStmt>();
        while (peek().type != Tok::End)
            prog->stmts.push_back(statement());
        return prog;
    }
};

// ---------- main ----------
int main() {
    const std::string src = R"(
        fn add(a, b) { return a + b; }
        fn square(n) { return n * n; }
        let x = add(2, 3) * 2;
        return square(x) - 1;
    )";

    try {
        auto program = Parser(tokenize(src)).parse();   // AST должен жить, пока работает интерпретатор
        Interp interp;
        Env global{{}, interp};
        ExecResult r = program->exec(global);
        if (r.returned) std::cout << r.value << "\n";   // 99
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << "\n";
    }
}
