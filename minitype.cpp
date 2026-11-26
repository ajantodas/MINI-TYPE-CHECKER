// ============================================================================
//  MiniType - Mini Type Checker for C / C++ / Java / Python (subset)
//  Compiler Construction Project
//
//  Phases:  Lexical Analysis -> Syntax Analysis (AST) -> Semantic Analysis
//           (Symbol Table, Variable Declaration, Type Inference,
//            Type Checking, Type Conversion, Operator Validation)
//
//  Usage:   ./minitype --serve [port]            (web UI + REST backend)
//           ./minitype --file prog.cpp [--lang c|cpp|java|py]   (JSON to stdout)
// ============================================================================
#include <bits/stdc++.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define CLOSESOCK closesocket
#define SOCKOPT_T const char*
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#define CLOSESOCK close
#define SOCKOPT_T const void*
#endif
using namespace std;

enum Lang { L_C, L_CPP, L_JAVA, L_PY };
static Lang LANG = L_CPP;

// ----------------------------------------------------------------------------
//  Diagnostics
// ----------------------------------------------------------------------------
struct Diag { string sev, phase, msg; int line, col; };
static vector<Diag> DIAGS;
static void diag(const string& sev, const string& phase, int line, int col, const string& msg) {
    for (auto& d : DIAGS) if (d.sev == sev && d.line == line && d.msg == msg) return;
    DIAGS.push_back({sev, phase, msg, line, col});
}
static string esc(const string& s) {
    string o;
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, 8, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o;
}

// ----------------------------------------------------------------------------
//  Language tables
// ----------------------------------------------------------------------------
static bool isTypeKw(const string& s) {
    static const set<string> c = {"int","float","double","char","void","long","short"};
    static const set<string> cpp = {"int","float","double","char","void","long","short","bool","auto","string"};
    static const set<string> java = {"int","float","double","char","void","long","short","byte","boolean","String","var"};
    if (LANG == L_C) return c.count(s);
    if (LANG == L_CPP) return cpp.count(s);
    if (LANG == L_JAVA) return java.count(s);
    return false;
}
static bool isModKw(const string& s) {
    static const set<string> m = {"const","static","final","public","private","protected","extern","unsigned","signed","volatile","abstract"};
    return LANG != L_PY && m.count(s);
}
static set<string> keywordSet() {
    set<string> k = {"if","else","while","for","return","break","continue"};
    auto add = [&](initializer_list<string> v) { for (auto& x : v) k.insert(x); };
    switch (LANG) {
        case L_C:    add({"int","float","double","char","void","long","short","unsigned","signed","const","static","extern","volatile","do","sizeof"}); break;
        case L_CPP:  add({"int","float","double","char","void","long","short","bool","auto","string","unsigned","signed","const","static","volatile","do","class","public","private","protected","using","namespace","new","extern"}); break;
        case L_JAVA: add({"int","float","double","char","void","long","short","byte","boolean","String","var","final","static","public","private","protected","abstract","do","class","new","import","package"}); break;
        case L_PY:   add({"def","elif","pass","import","from","as","True","False","None"}); break;
    }
    return k;
}
static string normType(const string& b) {
    if (b == "boolean") return "bool";
    if (b == "String" || b == "str") return "string";
    if (b == "short" || b == "byte" || b == "Integer") return "int";
    if (b == "Double") return "double";
    return b;
}

// ----------------------------------------------------------------------------
//  Lexical Analysis
// ----------------------------------------------------------------------------
struct Tok { string k, s; int line, col; };   // k: id kw int float str chr bool none op nl indent dedent end
struct Lexer {
    string src; size_t i = 0; int line = 1, col = 1; vector<Tok> out;
    vector<int> ind{0}; int paren = 0; bool lineStart = true; set<string> kws;
    char cur() { return i < src.size() ? src[i] : 0; }
    char at(size_t o) { return i + o < src.size() ? src[i + o] : 0; }
    void adv() { if (cur() == '\n') { line++; col = 1; } else col++; i++; }
    void push(const string& k, const string& s, int l, int c) { out.push_back({k, s, l, c}); }

    void handleIndent() {
        int n = 0; size_t j = i;
        while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) { n += src[j] == '\t' ? 4 : 1; j++; }
        if (j >= src.size() || src[j] == '\n' || src[j] == '\r' || src[j] == '#') { while (i < j) adv(); return; }
        while (i < j) adv();
        if (n > ind.back()) { ind.push_back(n); push("indent", "", line, 1); }
        else while (n < ind.back()) {
            ind.pop_back(); push("dedent", "", line, 1);
            if (n > ind.back()) { diag("error", "Lexical", line, 1, "inconsistent indentation"); ind.push_back(n); break; }
        }
    }
    void run() {
        kws = keywordSet();
        static const vector<string> ops3 = {"<<=",">>=","**=","//=","..."};
        static const vector<string> ops2 = {"++","--","+=","-=","*=","/=","%=","&=","|=","^=","==","!=","<=",">=","&&","||","<<",">>","->","::","**","//"};
        while (i < src.size()) {
            if (LANG == L_PY && lineStart && paren == 0) { handleIndent(); lineStart = false; if (i >= src.size()) break; }
            char c = cur();
            if (c == '\n') {
                if (LANG == L_PY && paren == 0 && !out.empty() && out.back().k != "nl" && out.back().k != "indent" && out.back().k != "dedent")
                    push("nl", "", line, col);
                adv(); lineStart = true; continue;
            }
            if (c == ' ' || c == '\t' || c == '\r') { adv(); continue; }
            int l = line, cl = col;
            if (LANG == L_PY && c == '#') { while (cur() && cur() != '\n') adv(); continue; }
            if (LANG != L_PY && c == '/' && at(1) == '/') { while (cur() && cur() != '\n') adv(); continue; }
            if (LANG != L_PY && c == '/' && at(1) == '*') {
                adv(); adv();
                while (cur() && !(cur() == '*' && at(1) == '/')) adv();
                if (!cur()) diag("error", "Lexical", l, cl, "unterminated block comment"); else { adv(); adv(); }
                continue;
            }
            if ((LANG == L_C || LANG == L_CPP) && c == '#') {
                bool first = true;   // preprocessor line: skip when first token of line
                for (int b = (int)out.size() - 1; b >= 0 && out[b].line == l; b--) first = false;
                if (first) { while (cur() && cur() != '\n') adv(); continue; }
            }
            if (isalpha((unsigned char)c) || c == '_') {
                string w;
                while (isalnum((unsigned char)cur()) || cur() == '_') { w += cur(); adv(); }
                if (LANG == L_CPP && w == "std" && cur() == ':' && at(1) == ':') { adv(); adv(); w.clear(); while (isalnum((unsigned char)cur()) || cur() == '_') { w += cur(); adv(); } }
                if (w == "true" || w == "false") { if (LANG != L_PY) { push("bool", w, l, cl); continue; } }
                if (w == "True" || w == "False") { if (LANG == L_PY) { push("bool", w, l, cl); continue; } }
                if ((w == "None" && LANG == L_PY) || (w == "null" && LANG == L_JAVA) || (w == "nullptr" && LANG == L_CPP) || (w == "NULL" && LANG == L_C)) { push("none", w, l, cl); continue; }
                if (LANG == L_PY && (w == "and" || w == "or" || w == "not" || w == "in" || w == "is")) { push("op", w, l, cl); continue; }
                push(kws.count(w) ? "kw" : "id", w, l, cl);
                continue;
            }
            if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)at(1)))) {
                string w; bool fl = false;
                if (c == '0' && (at(1) == 'x' || at(1) == 'X')) { w += cur(); adv(); w += cur(); adv(); while (isxdigit((unsigned char)cur())) { w += cur(); adv(); } }
                else {
                    while (isdigit((unsigned char)cur()) || cur() == '.' || cur() == '_' ||
                           ((cur() == 'e' || cur() == 'E') && (isdigit((unsigned char)at(1)) || ((at(1) == '-' || at(1) == '+') && isdigit((unsigned char)at(2)))))) {
                        if (cur() == '.') { if (fl) break; fl = true; }
                        if (cur() == 'e' || cur() == 'E') { fl = true; w += cur(); adv(); }
                        if (cur() != '_') w += cur();
                        adv();
                    }
                }
                string suf;
                while (isalpha((unsigned char)cur())) { suf += cur(); adv(); }
                if (suf == "f" || suf == "F") fl = true;
                string lt = fl ? "float" : "int";
                push(lt, w + suf, l, cl);
                continue;
            }
            if (c == '"' || (c == '\'')) {
                char q = c; string w(1, q); adv(); bool ok = false;
                while (cur() && cur() != '\n') {
                    if (cur() == '\\') { w += cur(); adv(); if (cur()) { w += cur(); adv(); } continue; }
                    if (cur() == q) { w += q; adv(); ok = true; break; }
                    w += cur(); adv();
                }
                if (!ok) diag("error", "Lexical", l, cl, string("unterminated ") + (q == '"' ? "string" : "character") + " literal");
                push((q == '\'' && LANG != L_PY) ? "chr" : "str", w, l, cl);
                continue;
            }
            string m;
            for (auto& o : ops3) if (src.compare(i, 3, o) == 0) { m = o; break; }
            if (m.empty()) for (auto& o : ops2) if (src.compare(i, 2, o) == 0) { m = o; break; }
            if (m.empty() && strchr("+-*/%=<>!&|^~?:.,;(){}[]", c)) m = string(1, c);
            if (m.empty()) { diag("error", "Lexical", l, cl, string("unexpected character '") + c + "'"); adv(); continue; }
            for (size_t z = 0; z < m.size(); z++) adv();
            if (m == "(" || m == "[" || m == "{") paren++;
            if ((m == ")" || m == "]" || m == "}") && paren > 0) paren--;
            push("op", m, l, cl);
        }
        if (LANG == L_PY) {
            if (!out.empty() && out.back().k != "nl" && out.back().k != "dedent") push("nl", "", line, col);
            while (ind.size() > 1) { ind.pop_back(); push("dedent", "", line, col); }
        }
        push("end", "", line, col);
    }
};

// ----------------------------------------------------------------------------
//  AST + Syntax Analysis (recursive descent, shared by all 4 languages)
// ----------------------------------------------------------------------------
struct Node; typedef shared_ptr<Node> NP;
struct Node { string kind, label, type, extra; int line = 0, col = 0, sym = -1; vector<NP> kids; };
static NP mk(const string& kind, const string& label, int line, int col = 0) { auto n = make_shared<Node>(); n->kind = kind; n->label = label; n->line = line; n->col = col; return n; }
struct ParseErr { string msg; int line, col; };

static string normOp(const string& o) {
    if (o == "and") return "&&"; if (o == "or") return "||"; if (o == "not") return "!"; return o;
}
struct Parser {
    vector<Tok> t; size_t pos = 0;
    Tok& peek(int o = 0) { size_t p = pos + o; return p < t.size() ? t[p] : t.back(); }
    Tok& next() { Tok& x = peek(); if (pos < t.size() - 1) pos++; return x; }
    bool isOp(const char* s, int o = 0) { return peek(o).k == "op" && peek(o).s == s; }
    bool isKw(const char* s, int o = 0) { return peek(o).k == "kw" && peek(o).s == s; }
    bool atEnd() { return peek().k == "end"; }
    string show(Tok& k) { if (k.k == "end") return "end of file"; if (k.k == "nl") return "end of line"; if (k.k == "indent") return "indent"; if (k.k == "dedent") return "dedent"; return k.s; }
    ParseErr err(const string& m, bool prev = false) {
        Tok& c = peek();
        if (pos > 0 && (prev || c.k == "end" || c.k == "nl" || c.k == "dedent")) { Tok& p = t[pos - 1]; return {m, p.line, p.col + (int)p.s.size()}; }
        return {m, c.line, c.col};
    }
    void expectOp(const char* s) {
        if (!isOp(s)) { bool prev = (string(s) == ";" || string(s) == ")") && pos > 0 && t[pos - 1].line < peek().line; throw err(string("expected '") + s + "' but found '" + show(peek()) + "'", prev); }
        next();
    }
    void expectNl() {
        if (peek().k == "nl") { next(); return; }
        if (peek().k == "end" || peek().k == "dedent") return;
        throw err("invalid syntax: unexpected '" + show(peek()) + "'");
    }
    bool declStart() {
        Tok& a = peek();
        if (a.k == "kw" && (isTypeKw(a.s) || isModKw(a.s))) return true;
        if (a.k == "id") { Tok& n = peek(1); if (n.k == "id") return true; if (n.k == "op" && n.s == "[" && isOp("]", 2) && peek(3).k == "id") return true; }
        return false;
    }
    string parseType() {
        string base;
        while (peek().k == "kw" && isModKw(peek().s)) { if (peek().s == "unsigned" || peek().s == "signed") base = "int"; next(); }
        Tok& a = peek();
        if (a.k == "kw" && isTypeKw(a.s)) {
            base = a.s; next();
            if (base == "long" || base == "short") while (peek().k == "kw" && (peek().s == "long" || peek().s == "int")) next();
        } else if (base.empty()) {
            if (a.k == "id") { base = a.s; next(); } else throw err("expected a type but found '" + show(a) + "'");
        }
        int ptr = 0; while (isOp("*")) { ptr++; next(); }
        while (isOp("&")) next();
        string ty = normType(base);
        if (ptr) { if (ty == "char" && ptr == 1) ty = "string"; else ty += string(ptr, '*'); }
        while (isOp("[") && isOp("]", 1)) { next(); next(); ty += "[]"; }
        return ty;
    }

    // ---------------- expressions ----------------
    NP expr() { return assignment(); }
    NP assignment() {
        NP l = ternary();
        static const set<string> as = {"=","+=","-=","*=","/=","%=","&=","|=","^=","<<=",">>=","**=","//="};
        if (peek().k == "op" && as.count(peek().s)) {
            Tok o = next(); NP r = assignment();
            NP n = mk("Assign", o.s, o.line, o.col); n->kids = {l, r}; return n;
        }
        return l;
    }
    NP ternary() {
        NP c = binary(1);
        if (LANG != L_PY && isOp("?")) {
            Tok o = next(); NP a = assignment(); expectOp(":"); NP b = assignment();
            NP n = mk("Cond", "?:", o.line, o.col); n->kids = {c, a, b}; return n;
        }
        if (LANG == L_PY && isKw("if") ) { // a if c else b
            Tok o = next(); NP cond = binary(1);
            if (!isKw("else")) throw err("expected 'else' in conditional expression");
            next(); NP b = ternary();
            NP n = mk("Cond", "if-else", o.line, o.col); n->kids = {cond, c, b}; return n;
        }
        return c;
    }
    int prec(const Tok& k) {
        if (k.k != "op") return 0;
        string o = normOp(k.s);
        if (o == "||") return 1; if (o == "&&") return 2; if (o == "|") return 3; if (o == "^") return 4; if (o == "&") return 5;
        if (o == "==" || o == "!=" || k.s == "is") return 6;
        if (o == "<" || o == ">" || o == "<=" || o == ">=" || k.s == "in") return 7;
        if (o == "<<" || o == ">>") return 8; if (o == "+" || o == "-") return 9;
        if (o == "*" || o == "/" || o == "%" || o == "//") return 10; if (o == "**") return 11;
        return 0;
    }
    NP binary(int minp) {
        NP l = unary();
        while (true) {
            int p = prec(peek()); if (p == 0 || p < minp) break;
            Tok o = next(); NP r = binary(p + 1);
            NP n = mk("Binary", o.s, o.line, o.col); n->kids = {l, r}; l = n;
        }
        return l;
    }
    NP unary() {
        Tok& a = peek();
        if (a.k == "op" && (a.s == "!" || a.s == "-" || a.s == "+" || a.s == "~" || a.s == "++" || a.s == "--" || a.s == "not" || a.s == "&" || a.s == "*")) {
            Tok o = next(); NP e = unary(); NP n = mk("Unary", o.s, o.line, o.col); n->kids = {e}; return n;
        }
        if (LANG != L_PY && isOp("(") && peek(1).k == "kw" && isTypeKw(peek(1).s) && isOp(")", 2)) {
            Tok o = next(); string ty = normType(next().s); next();
            NP e = unary(); NP n = mk("Cast", "(" + ty + ")", o.line, o.col); n->extra = ty; n->kids = {e}; return n;
        }
        return postfix();
    }
    static string qname(NP n) {
        if (n->kind == "Ident") return n->label;
        if (n->kind == "Member" && n->kids.empty()) return n->label;
        return "";
    }
    NP postfix() {
        NP e = primary();
        while (true) {
            if (isOp("(")) {
                Tok o = next(); string nm = qname(e);
                NP c = mk("Call", nm.empty() ? "?" : nm, o.line, e->col ? e->col : o.col);
                if (!isOp(")")) { do { c->kids.push_back(expr()); } while (isOp(",") && (next(), true)); }
                expectOp(")"); e = c;
            } else if (isOp("[")) {
                Tok o = next(); NP i = expr(); expectOp("]");
                NP n = mk("Index", "[]", o.line, o.col); n->kids = {e, i}; e = n;
            } else if (isOp(".") || isOp("->")) {
                next(); if (peek().k != "id" && peek().k != "kw") throw err("expected member name after '.'");
                Tok m = next(); string q = qname(e);
                NP n;
                if (!q.empty()) { n = mk("Member", q + "." + m.s, m.line, e->col); }
                else { n = mk("Member", "." + m.s, m.line, m.col); n->kids = {e}; }
                e = n;
            } else if (isOp("++") || isOp("--")) {
                Tok o = next(); NP n = mk("Unary", o.s, o.line, o.col); n->extra = "post"; n->kids = {e}; e = n;
            } else break;
        }
        return e;
    }
    NP primary() {
        Tok a = peek();
        if (a.k == "int" || a.k == "float" || a.k == "str" || a.k == "chr" || a.k == "bool" || a.k == "none") { next(); return lit(a); }
        if (a.k == "id") { next(); return mk("Ident", a.s, a.line, a.col); }
        if (a.k == "kw" && a.s == "new") {
            next(); Tok b = peek(); if (b.k != "id" && !(b.k == "kw" && isTypeKw(b.s))) throw err("expected type after 'new'");
            next(); string ty = normType(b.s); NP n = mk("New", "new " + ty, a.line, a.col);
            if (isOp("[")) { next(); n->kids.push_back(expr()); expectOp("]"); ty += "[]"; }
            else if (isOp("(")) { next(); if (!isOp(")")) { do { n->kids.push_back(expr()); } while (isOp(",") && (next(), true)); } expectOp(")"); }
            n->extra = ty; return n;
        }
        if (a.k == "op" && a.s == "(") { next(); NP e = expr(); expectOp(")"); return e; }
        if (a.k == "op" && a.s == "[" && LANG == L_PY) {
            next(); NP n = mk("ArrayInit", "list", a.line, a.col); n->extra = "list";
            if (!isOp("]")) { do { n->kids.push_back(expr()); } while (isOp(",") && (next(), true)); }
            expectOp("]"); return n;
        }
        if (a.k == "op" && a.s == "{" && LANG != L_PY) return arrayInit();
        throw err("expected an expression but found '" + show(a) + "'");
    }
    NP lit(Tok& a) {
        NP n = mk("Literal", a.s, a.line, a.col); n->extra = a.k; return n;
    }
    NP arrayInit() {
        Tok a = next(); NP n = mk("ArrayInit", "{...}", a.line, a.col); n->extra = "brace";
        if (!isOp("}")) { do { if (isOp("}")) break; n->kids.push_back(expr()); } while (isOp(",") && (next(), true)); }
        expectOp("}"); return n;
    }

    // ---------------- statements ----------------
    NP program() {
        NP p = mk("Program", "program", 1);
        while (!atEnd()) { size_t s = pos; NP x = stmt(); if (x) p->kids.push_back(x); if (pos == s) next(); }
        return p;
    }
    void sync(size_t start) {
        if (LANG == L_PY) { while (!atEnd() && peek().k != "nl") next(); if (peek().k == "nl") next(); }
        else {
            while (!atEnd()) { if (isOp(";")) { next(); break; } if (isOp("}")) break; next(); }
        }
        if (pos == start) next();
    }
    NP stmt() {
        size_t start = pos;
        try { return LANG == L_PY ? stmtPy() : stmtC(); }
        catch (ParseErr& e) { diag("error", "Syntax", e.line, e.col, e.msg); sync(start); return mk("Error", "syntax error", e.line, e.col); }
    }
    NP block() {
        Tok o = peek(); expectOp("{"); NP b = mk("Block", "{ }", o.line, o.col);
        while (!isOp("}") && !atEnd()) { size_t s = pos; NP x = stmt(); if (x) b->kids.push_back(x); if (pos == s) next(); }
        if (isOp("}")) next(); else diag("error", "Syntax", o.line, o.col, "missing closing '}' for block opened here");
        return b;
    }
    NP exprStmt() { NP e = expr(); NP s = mk("ExprStmt", "", e->line, e->col); s->kids = {e}; expectOp(";"); return s; }
    NP declarators(const string& ty) {
        NP ds = mk("Decls", ty, peek().line);
        do {
            if (peek().k != "id") throw err("expected identifier in declaration but found '" + show(peek()) + "'");
            Tok nm = next(); string t = ty; bool sized = false;
            while (isOp("[")) { next(); if (!isOp("]")) { expr(); sized = true; } expectOp("]"); t += "[]"; }
            (void)sized;
            NP v = mk("VarDecl", nm.s, nm.line, nm.col); v->extra = t;
            if (isOp("=")) { next(); v->kids.push_back(isOp("{") ? arrayInit() : expr()); }
            ds->kids.push_back(v);
        } while (isOp(",") && (next(), true));
        return ds;
    }
    NP funcRest(const string& ret, const Tok& nm) {
        NP f = mk("Func", nm.s, nm.line, nm.col); f->extra = ret; expectOp("(");
        if (isKw("void") && isOp(")", 1)) next();
        while (!isOp(")") && !atEnd()) {
            Tok pt = peek(); string ty = parseType(); string nmn = "";
            if (peek().k == "id") nmn = next().s;
            while (isOp("[")) { next(); expectOp("]"); ty += "[]"; }
            if (isOp("=")) { next(); expr(); }
            NP p = mk("Param", nmn, pt.line, pt.col); p->extra = ty; f->kids.push_back(p);
            if (isOp(",")) next(); else break;
        }
        expectOp(")");
        while (isKw("const")) next();
        if (isOp("{")) f->kids.push_back(block()); else expectOp(";");
        return f;
    }
    NP stmtC() {
        { int m = 0; while (peek(m).k == "kw" && isModKw(peek(m).s)) m++; if (m && peek(m).k == "kw" && peek(m).s == "class") pos += m; }
        Tok a = peek();
        if (a.k == "op" && a.s == ";") { next(); return mk("Empty", ";", a.line); }
        if (a.k == "op" && a.s == "{") return block();
        if (a.k == "kw") {
            if (a.s == "if") {
                next(); expectOp("("); NP c = expr(); expectOp(")"); NP th = stmt(); NP n = mk("If", "if", a.line, a.col); n->kids = {c, th};
                if (isKw("else")) { next(); n->kids.push_back(stmt()); } return n;
            }
            if (a.s == "while") { next(); expectOp("("); NP c = expr(); expectOp(")"); NP b = stmt(); NP n = mk("While", "while", a.line, a.col); n->kids = {c, b}; return n; }
            if (a.s == "do") {
                next(); NP b = stmt(); if (!isKw("while")) throw err("expected 'while' after do-body"); next();
                expectOp("("); NP c = expr(); expectOp(")"); expectOp(";"); NP n = mk("DoWhile", "do-while", a.line, a.col); n->kids = {b, c}; return n;
            }
            if (a.s == "for") {
                next(); expectOp("("); NP init, cond, step;
                if (declStart()) {
                    string ty = parseType();
                    if (peek().k == "id" && isOp(":", 1)) { // for-each
                        Tok v = next(); next(); NP it = expr(); expectOp(")"); NP body = stmt();
                        NP n = mk("ForIn", v.s, a.line, a.col); n->extra = ty; n->kids = {it, body}; return n;
                    }
                    init = declarators(ty);
                } else if (!isOp(";")) { NP e = expr(); init = mk("ExprStmt", "", e->line); init->kids = {e}; }
                else init = mk("Empty", "", a.line);
                expectOp(";");
                cond = isOp(";") ? mk("Empty", "", a.line) : expr(); expectOp(";");
                step = isOp(")") ? mk("Empty", "", a.line) : expr(); expectOp(")");
                NP body = stmt(); NP n = mk("For", "for", a.line, a.col); n->kids = {init, cond, step, body}; return n;
            }
            if (a.s == "return") {
                next(); NP n = mk("Return", "return", a.line, a.col); if (!isOp(";")) n->kids.push_back(expr()); expectOp(";"); return n;
            }
            if (a.s == "break" || a.s == "continue") { next(); expectOp(";"); return mk(a.s == "break" ? "Break" : "Continue", a.s, a.line, a.col); }
            if (a.s == "using" || a.s == "import" || a.s == "package") { while (!isOp(";") && !atEnd()) next(); expectOp(";"); return mk("Empty", a.s, a.line); }
            if (a.s == "class") {
                next(); if (peek().k != "id") throw err("expected class name"); Tok nm = next();
                while (!isOp("{") && !atEnd()) next();
                expectOp("{"); NP c = mk("Class", nm.s, a.line, a.col);
                while (!isOp("}") && !atEnd()) { size_t s = pos; NP x = stmt(); if (x) c->kids.push_back(x); if (pos == s) next(); }
                if (isOp("}")) next(); else diag("error", "Syntax", a.line, a.col, "missing closing '}' for class '" + nm.s + "'");
                if (isOp(";")) next(); return c;
            }
            if ((a.s == "public" || a.s == "private" || a.s == "protected") && isOp(":", 1)) { next(); next(); return mk("Empty", "access", a.line); }
        }
        if (declStart()) {
            string ty = parseType();
            if (isOp("(")) { Tok ctor{"id", ty, a.line, a.col}; return funcRest("void", ctor); } // constructor
            if (peek().k == "id" && isOp("(", 1)) { Tok nm = next(); return funcRest(ty, nm); }
            NP d = declarators(ty); expectOp(";"); return d;
        }
        return exprStmt();
    }

    // ---- Python ----
    string annotation() {
        if (peek().k != "id" && peek().k != "none" && peek().k != "kw") throw err("expected type annotation");
        string b = normType(next().s);
        if (isOp("[")) { int d = 0; do { if (isOp("[")) d++; if (isOp("]")) d--; next(); } while (d > 0 && !atEnd()); b = "list"; }
        return b == "None" ? "void" : b;
    }
    NP suite() {
        expectOp(":");
        NP b = mk("Block", "suite", peek().line); b->extra = "py";
        if (peek().k == "nl") {
            next(); if (peek().k != "indent") throw err("expected an indented block");
            next();
            while (peek().k != "dedent" && !atEnd()) { size_t s = pos; NP x = stmt(); if (x) b->kids.push_back(x); if (pos == s) next(); }
            if (peek().k == "dedent") next();
        } else b->kids.push_back(stmt());
        return b;
    }
    NP stmtPy() {
        while (peek().k == "nl" || peek().k == "indent") next();
        if (peek().k == "dedent") { next(); return nullptr; }
        if (atEnd()) return nullptr;
        Tok a = peek();
        if (a.k == "kw") {
            if (a.s == "def") {
                next(); if (peek().k != "id") throw err("expected function name"); Tok nm = next();
                NP f = mk("Func", nm.s, nm.line, nm.col); f->extra = "";
                expectOp("(");
                while (!isOp(")") && !atEnd()) {
                    if (peek().k != "id") throw err("expected parameter name"); Tok p = next();
                    NP pn = mk("Param", p.s, p.line, p.col); pn->extra = "unknown";
                    if (isOp(":")) { next(); pn->extra = annotation(); }
                    if (isOp("=")) { next(); expr(); }
                    f->kids.push_back(pn); if (isOp(",")) next(); else break;
                }
                expectOp(")");
                if (isOp("->")) { next(); f->extra = annotation(); }
                f->kids.push_back(suite()); return f;
            }
            if (a.s == "if" || a.s == "elif") {
                next(); NP c = expr(); NP th = suite(); NP n = mk("If", "if", a.line, a.col); n->kids = {c, th};
                while (peek().k == "nl") next();
                if (isKw("elif")) n->kids.push_back(stmtPy());
                else if (isKw("else")) { next(); n->kids.push_back(suite()); }
                return n;
            }
            if (a.s == "while") { next(); NP c = expr(); NP b = suite(); NP n = mk("While", "while", a.line, a.col); n->kids = {c, b}; return n; }
            if (a.s == "for") {
                next(); if (peek().k != "id") throw err("expected loop variable"); Tok v = next();
                if (!(peek().k == "op" && peek().s == "in")) throw err("expected 'in' in for loop"); next();
                NP it = expr(); NP b = suite(); NP n = mk("ForIn", v.s, a.line, a.col); n->extra = "auto"; n->kids = {it, b}; return n;
            }
            if (a.s == "return") { next(); NP n = mk("Return", "return", a.line, a.col); if (peek().k != "nl" && !atEnd()) n->kids.push_back(expr()); expectNl(); return n; }
            if (a.s == "pass") { next(); expectNl(); return mk("Empty", "pass", a.line); }
            if (a.s == "break" || a.s == "continue") { next(); expectNl(); return mk(a.s == "break" ? "Break" : "Continue", a.s, a.line, a.col); }
            if (a.s == "import" || a.s == "from") { while (peek().k != "nl" && !atEnd()) next(); expectNl(); return mk("Empty", "import", a.line); }
        }
        if (a.k == "id" && isOp(":", 1)) {
            Tok nm = next(); next(); string ty = annotation(); NP v = mk("VarDecl", nm.s, nm.line, nm.col); v->extra = ty;
            if (isOp("=")) { next(); v->kids.push_back(expr()); }
            expectNl(); NP ds = mk("Decls", ty, nm.line); ds->kids.push_back(v); return ds;
        }
        NP e = expr(); NP s = mk("ExprStmt", "", e->line, e->col); s->kids = {e}; expectNl(); return s;
    }
};

// ----------------------------------------------------------------------------
//  Type system helpers
// ----------------------------------------------------------------------------
static bool isNum(const string& t) { return t == "int" || t == "long" || t == "char" || t == "float" || t == "double"; }
static bool isIntegral(const string& t) { return t == "int" || t == "long" || t == "char"; }
static bool isArr(const string& t) { return t.size() > 2 && t.substr(t.size() - 2) == "[]"; }
static bool isKnown(const string& t) {
    static const set<string> k = {"int","long","float","double","bool","char","string","void","none","stream","list"};
    return k.count(t) || isArr(t);
}
static bool unk(const string& t) { return !isKnown(t); }
static int rankOf(const string& t) {
    if (t == "bool") return 0; if (t == "char") return 1; if (t == "int") return 2; if (t == "long") return 3; if (t == "float") return 4; if (t == "double") return 5; return -1;
}

// ----------------------------------------------------------------------------
//  Semantic Analysis: Symbol Table + Type Checker
// ----------------------------------------------------------------------------
struct Sym {
    string name, type, kind, scope; int line = 0, col = 0, level = 0, uses = 0;
    bool inferred = false, init = true, isParam = false; vector<string> ptypes; string ret;
};
struct Conv { int line; string from, to, kind, note; };
struct Builtin { string ret; int mn, mx; };

static const map<string, Builtin>& builtins() {
    static map<string, Builtin> b = {
        {"printf",{"int",1,-1}},{"scanf",{"int",1,-1}},{"puts",{"int",1,1}},{"strlen",{"int",1,1}},{"atoi",{"int",1,1}},{"atof",{"double",1,1}},
        {"abs",{"T",1,1}},{"fabs",{"double",1,1}},{"sqrt",{"double",1,1}},{"pow",{"double",2,2}},{"sin",{"double",1,1}},{"cos",{"double",1,1}},
        {"tan",{"double",1,1}},{"log",{"double",1,1}},{"exp",{"double",1,1}},{"floor",{"double",1,1}},{"ceil",{"double",1,1}},{"rand",{"int",0,0}},
        {"getchar",{"int",0,0}},{"exit",{"void",1,1}},{"free",{"void",1,1}},{"malloc",{"unknown",1,1}},{"strcpy",{"unknown",2,2}},{"strcmp",{"int",2,2}},
        {"strcat",{"unknown",2,2}},{"max",{"P",2,2}},{"min",{"P",2,2}},{"swap",{"void",2,2}},{"to_string",{"string",1,1}},{"stoi",{"int",1,1}},{"stod",{"double",1,1}},
        {"getline",{"void",2,2}},{"print",{"void",0,-1}},{"len",{"int",1,1}},{"input",{"string",0,1}},{"range",{"range",1,3}},{"round",{"int",1,2}},
        {"System.out.println",{"void",0,1}},{"System.out.print",{"void",0,1}},{"System.out.printf",{"void",1,-1}},{"Math.sqrt",{"double",1,1}},
        {"Math.pow",{"double",2,2}},{"Math.abs",{"T",1,1}},{"Math.max",{"P",2,2}},{"Math.min",{"P",2,2}},{"Math.floor",{"double",1,1}},{"Math.ceil",{"double",1,1}},
        {"Integer.parseInt",{"int",1,1}},{"Double.parseDouble",{"double",1,1}},{"String.valueOf",{"string",1,1}},{"math.sqrt",{"float",1,1}},{"math.pow",{"float",2,2}},
        {"math.floor",{"int",1,1}},{"math.ceil",{"int",1,1}},{"sum",{"unknown",1,1}},{"sorted",{"list",1,1}},{"str",{"string",1,1}},{"int",{"int",1,1}},
        {"float",{"float",1,1}},{"bool",{"bool",1,1}},{"cin.get",{"unknown",0,0}},{"endl",{"unknown",0,0}}
    };
    return b;
}

struct Checker {
    vector<Sym> syms; vector<map<string, int>> scopes; vector<string> scopeNames; vector<Conv> convs;
    int curFunc = -1; string curRet; bool sawRet = false; vector<string> retSeen; int loopDepth = 0; int blockCounter = 0;

    void push(const string& n) { scopes.emplace_back(); scopeNames.push_back(n); }
    void pop() {
        for (auto& kv : scopes.back()) { Sym& s = syms[kv.second]; if (s.kind == "variable" && s.uses == 0 && !s.isParam) diag("warning", "Semantic", s.line, s.col, "variable '" + s.name + "' is declared but never used"); }
        scopes.pop_back(); scopeNames.pop_back();
    }
    int lookup(const string& n) { for (int i = (int)scopes.size() - 1; i >= 0; i--) { auto f = scopes[i].find(n); if (f != scopes[i].end()) return f->second; } return -1; }
    int declare(const string& name, const string& type, const string& kind, int line, int col, bool inferred = false, bool init = true) {
        auto f = scopes.back().find(name);
        if (f != scopes.back().end()) { diag("error", "Semantic", line, col, "redeclaration of '" + name + "' (previously declared at line " + to_string(syms[f->second].line) + ")"); return f->second; }
        Sym s; s.name = name; s.type = type; s.kind = kind; s.line = line; s.col = col; s.inferred = inferred; s.init = init;
        s.level = (int)scopes.size() - 1; s.scope = scopeNames.back(); syms.push_back(s);
        scopes.back()[name] = (int)syms.size() - 1; return (int)syms.size() - 1;
    }
    void addConv(int line, const string& from, const string& to, const string& kind, const string& note) {
        for (auto& c : convs) if (c.line == line && c.from == from && c.to == to && c.note == note) return;
        convs.push_back({line, from, to, kind, note});
    }
    // can value of type R be stored in L ?
    bool assignCompat(const string& L, const string& R, int line, int col, const string& ctx) {
        if (unk(L) || unk(R) || L == R) return true;
        bool java = LANG == L_JAVA, py = LANG == L_PY;
        if (R == "none") return true;
        if (isNum(L) && isNum(R)) {
            if (rankOf(R) < rankOf(L) || (L == "float" && R == "long")) { addConv(line, R, L, "implicit", "widening in " + ctx); return true; }
            if (java) { diag("error", "Semantic", line, col, "incompatible types: possible lossy conversion from " + R + " to " + L + " (" + ctx + ")"); return false; }
            if (py) return true;
            diag("warning", "Semantic", line, col, "implicit narrowing conversion from '" + R + "' to '" + L + "' in " + ctx + " may lose data");
            addConv(line, R, L, "implicit", "narrowing in " + ctx); return true;
        }
        if (L == "bool" && (isNum(R))) { if (java) { diag("error", "Semantic", line, col, "incompatible types: " + R + " cannot be converted to boolean"); return false; } addConv(line, R, L, "implicit", "numeric to bool in " + ctx); return true; }
        if (isNum(L) && R == "bool") { if (java) { diag("error", "Semantic", line, col, "incompatible types: boolean cannot be converted to " + L); return false; } addConv(line, R, L, "implicit", "bool to numeric in " + ctx); return true; }
        diag("error", "Semantic", line, col, "type mismatch: cannot convert '" + R + "' to '" + L + "' (" + ctx + ")");
        return false;
    }
    string promote(const string& a, const string& b, int line, const string& op) {
        int ra = max(rankOf(a), 2), rb = max(rankOf(b), 2); int r = max(ra, rb);
        string res = r == 2 ? "int" : r == 3 ? "long" : r == 4 ? "float" : "double";
        if (a != res) addConv(line, a, res, "implicit", "usual arithmetic conversion for '" + op + "'");
        if (b != res) addConv(line, b, res, "implicit", "usual arithmetic conversion for '" + op + "'");
        return res;
    }
    string binType(const string& opRaw, const string& a, const string& b, int line, int col) {
        string op = normOp(opRaw); bool java = LANG == L_JAVA, py = LANG == L_PY;
        bool cmp = op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
        bool logic = op == "&&" || op == "||";
        if (opRaw == "is" || opRaw == "in") return "bool";
        if (a == "stream" && (op == "<<" || op == ">>")) return "stream";
        if (unk(a) || unk(b)) return (cmp || logic) ? "bool" : "unknown";
        auto bad = [&]() { diag("error", "Semantic", line, col, "invalid operands to binary '" + opRaw + "' (types '" + a + "' and '" + b + "')"); return string("unknown"); };
        auto truthy = [&](const string& t) { if (java) return t == "bool"; return t == "bool" || isNum(t) || (py && (t == "string" || t == "list")); };
        if (logic) return (truthy(a) && truthy(b)) ? "bool" : bad();
        bool an = isNum(a) || a == "bool", bn = isNum(b) || b == "bool";
        if (cmp) {
            if (an && bn) { if (java && (a == "bool") != (b == "bool")) return bad(); if (a != b && isNum(a) && isNum(b)) promote(a, b, line, opRaw); return "bool"; }
            if (a == "string" && b == "string") { if (java && op != "==" && op != "!=") return bad(); return "bool"; }
            if (a == b && (op == "==" || op == "!=")) return "bool";
            return bad();
        }
        if (op == "&" || op == "|" || op == "^" || op == "<<" || op == ">>") {
            if (java && a == "bool" && b == "bool" && op != "<<" && op != ">>") return "bool";
            bool ia = isIntegral(a) || a == "bool", ib = isIntegral(b) || b == "bool";
            if (ia && ib) return promote(a == "bool" ? "int" : a, b == "bool" ? "int" : b, line, opRaw);
            return bad();
        }
        if (op == "+" ) {
            if (a == "string" || b == "string") {
                if (a == "string" && b == "string") return "string";
                if (java) { addConv(line, a == "string" ? b : a, "string", "implicit", "string concatenation"); return "string"; }
                return bad();
            }
        }
        if (op == "*" && py && ((a == "string" && isIntegral(b)) || (b == "string" && isIntegral(a)))) return "string";
        if (op == "%" && py && a == "string") return "string";
        if (!an || !bn) return bad();
        if (java && (a == "bool" || b == "bool")) return bad();
        string pa = a == "bool" ? "int" : a, pb = b == "bool" ? "int" : b;
        if (a == "bool") addConv(line, "bool", "int", "implicit", "bool promoted in '" + opRaw + "'");
        if (b == "bool") addConv(line, "bool", "int", "implicit", "bool promoted in '" + opRaw + "'");
        if (op == "%") { if (!java && !py && (!isIntegral(pa) || !isIntegral(pb))) return bad(); return promote(pa, pb, line, opRaw); }
        if (op == "//") { string r = promote(pa, pb, line, opRaw); return r; }
        if (op == "**") { return (isIntegral(pa) && isIntegral(pb)) ? "int" : "float"; }
        if (op == "/" && py) { if (pa != "float") addConv(line, pa, "float", "implicit", "true division"); if (pb != "float") addConv(line, pb, "float", "implicit", "true division"); return "float"; }
        if (op == "+" || op == "-" || op == "*" || op == "/") return promote(pa, pb, line, opRaw);
        return bad();
    }
    bool isConstZero(NP n) { return n->kind == "Literal" && (n->label == "0" || n->label == "0.0"); }
    void condCheck(NP c, const string& what) {
        string t = expr(c);
        if (unk(t) || t == "bool") return;
        if (LANG == L_JAVA) { diag("error", "Semantic", c->line, c->col, "incompatible types: " + t + " cannot be converted to boolean (" + what + " condition)"); return; }
        if (isNum(t)) { addConv(c->line, t, "bool", "implicit", "condition of " + what); return; }
        if (LANG == L_PY) return;
        diag("error", "Semantic", c->line, c->col, "condition of " + what + " must be boolean/numeric, found '" + t + "'");
    }
    string elemOf(const string& t) { return isArr(t) ? t.substr(0, t.size() - 2) : "unknown"; }

    string expr(NP n) { n->type = expr2(n); return n->type; }
    string expr2(NP n) {
        const string& k = n->kind;
        if (k == "Literal") {
            const string& e = n->extra;
            if (e == "int") { try { if (n->label.size() > 9 && stoll(n->label, nullptr, 0) > 2147483647LL) return "long"; } catch (...) { return "long"; } if (!n->label.empty() && (n->label.back() == 'L' || n->label.back() == 'l')) return "long"; return "int"; }
            if (e == "float") { if (!n->label.empty() && (n->label.back() == 'f' || n->label.back() == 'F')) return "float"; return LANG == L_PY ? "float" : "double"; }
            if (e == "str") return "string"; if (e == "chr") return "char"; if (e == "bool") return "bool"; return "none";
        }
        if (k == "Ident") {
            int s = lookup(n->label);
            if (s < 0) {
                if (n->label == "cout" || n->label == "cin" || n->label == "cerr") return "stream";
                if (n->label == "endl" || n->label == "System" || n->label == "Math" || n->label == "math" || n->label == "EOF" || n->label == "stdin" || n->label == "stdout" || n->label == "args") return "unknown";
                if (builtins().count(n->label)) return "unknown";
                diag("error", "Semantic", n->line, n->col, "use of undeclared identifier '" + n->label + "'"); return "unknown";
            }
            Sym& sy = syms[s]; sy.uses++; n->sym = s;
            if (!sy.init) { diag("warning", "Semantic", n->line, n->col, "variable '" + sy.name + "' may be used before it is initialized"); sy.init = true; }
            return sy.kind == "function" ? "unknown" : sy.type;
        }
        if (k == "Member") {
            if (!n->kids.empty()) { expr(n->kids[0]); return "unknown"; }
            string first = n->label.substr(0, n->label.find('.')); int s = lookup(first); if (s >= 0) syms[s].uses++;
            return "unknown";
        }
        if (k == "ArrayInit") {
            string et = ""; for (auto& c : n->kids) { string t = expr(c); if (et.empty()) et = t; else if (et != t) { if (isNum(et) && isNum(t)) et = rankOf(t) > rankOf(et) ? t : et; else if (!unk(t) && !unk(et) && LANG != L_PY) diag("error", "Semantic", c->line, c->col, "array initializer has mixed element types '" + et + "' and '" + t + "'"); } }
            if (n->extra == "list") return "list";
            return (et.empty() ? "unknown" : et) + "[]";
        }
        if (k == "New") { for (auto& c : n->kids) { string t = expr(c); if (n->extra.size() && isArr(n->extra) && !unk(t) && !isIntegral(t)) diag("error", "Semantic", c->line, c->col, "array size must be an integer, found '" + t + "'"); } return n->extra; }
        if (k == "Cast") {
            string from = expr(n->kids[0]), to = n->extra;
            if (!unk(from) && !unk(to)) {
                bool ok = (isNum(from) || from == "bool") && (isNum(to) || to == "bool"); if (from == to) ok = true;
                if (!ok) diag("error", "Semantic", n->line, n->col, "invalid cast from '" + from + "' to '" + to + "'");
                else if (from != to) addConv(n->line, from, to, "explicit", "cast " + n->label);
            }
            return to;
        }
        if (k == "Cond") {
            condCheck(n->kids[0], "ternary"); string a = expr(n->kids[1]), b = expr(n->kids[2]);
            if (a == b) return a; if (isNum(a) && isNum(b)) return promote(a, b, n->line, "?:");
            if (unk(a) || unk(b)) return "unknown";
            diag("error", "Semantic", n->line, n->col, "ternary branches have incompatible types '" + a + "' and '" + b + "'"); return "unknown";
        }
        if (k == "Index") {
            string b = expr(n->kids[0]), i = expr(n->kids[1]);
            if (!unk(i) && !isIntegral(i)) diag("error", "Semantic", n->kids[1]->line, n->kids[1]->col, "array index must be an integer, found '" + i + "'");
            if (isArr(b)) return elemOf(b); if (b == "string") return LANG == L_PY ? "string" : "char"; if (b == "list") return "unknown";
            if (!unk(b)) diag("error", "Semantic", n->line, n->col, "subscripted value of type '" + b + "' is not an array"); return "unknown";
        }
        if (k == "Unary") {
            const string& o = n->label; NP e = n->kids[0];
            if (o == "&") { if (e->kind == "Ident") { int s = lookup(e->label); if (s >= 0) { syms[s].uses++; syms[s].init = true; e->type = syms[s].type; } else expr(e); } else expr(e); return "unknown"; }
            string t = expr(e);
            if (o == "*") return "unknown";
            if (o == "++" || o == "--") {
                if (e->kind != "Ident" && e->kind != "Index" && e->kind != "Member") diag("error", "Semantic", n->line, n->col, "operand of '" + o + "' must be a variable");
                else if (!unk(t) && !isNum(t)) diag("error", "Semantic", n->line, n->col, "cannot apply '" + o + "' to type '" + t + "'");
                return t;
            }
            if (unk(t)) return (o == "!" || o == "not") ? "bool" : "unknown";
            if (o == "!" || o == "not") {
                bool okk = LANG == L_JAVA ? t == "bool" : (t == "bool" || isNum(t) || LANG == L_PY);
                if (!okk) diag("error", "Semantic", n->line, n->col, "invalid operand type '" + t + "' for unary '" + o + "'"); return "bool";
            }
            if (o == "~") { if (!isIntegral(t) && t != "bool") { diag("error", "Semantic", n->line, n->col, "invalid operand type '" + t + "' for unary '~'"); return "unknown"; } return t == "bool" ? "int" : t; }
            if (!isNum(t) && !(t == "bool" && LANG != L_JAVA)) { diag("error", "Semantic", n->line, n->col, "invalid operand type '" + t + "' for unary '" + o + "'"); return "unknown"; }
            return t == "bool" ? "int" : (rankOf(t) < 2 ? "int" : t);
        }
        if (k == "Binary") {
            string a = expr(n->kids[0]);
            if (a == "stream" && normOp(n->label) == ">>" && n->kids[1]->kind == "Ident") { int s = lookup(n->kids[1]->label); if (s >= 0) syms[s].init = true; }
            string b = expr(n->kids[1]);
            string op = normOp(n->label);
            if ((op == "/" || op == "%" || op == "//") && isConstZero(n->kids[1])) diag("warning", "Semantic", n->line, n->col, "division by zero");
            return binType(n->label, a, b, n->line, n->col);
        }
        if (k == "Assign") return assign(n);
        if (k == "Call") return call(n);
        return "unknown";
    }
    string assign(NP n) {
        NP l = n->kids[0], r = n->kids[1]; const string& op = n->label;
        string rt = expr(r);
        if (l->kind == "Ident") {
            int s = lookup(l->label);
            if (LANG == L_PY && op == "=") {
                auto f = scopes.back().find(l->label);
                if (f == scopes.back().end()) { int id = declare(l->label, rt == "none" ? "unknown" : rt, "variable", l->line, l->col, true, true); l->sym = id; l->type = rt; syms[id].uses = 0; return rt; }
                s = f->second;
            }
            if (s < 0) { l->type = "unknown"; diag("error", "Semantic", l->line, l->col, "assignment to undeclared variable '" + l->label + "'"); return "unknown"; }
            Sym& sy = syms[s]; l->sym = s; l->type = sy.type;
            if (sy.kind == "function") { diag("error", "Semantic", l->line, l->col, "cannot assign to function '" + sy.name + "'"); return "unknown"; }
            if (op != "=") { sy.uses++; if (!sy.init) { diag("warning", "Semantic", l->line, l->col, "variable '" + sy.name + "' may be used before it is initialized"); } }
            sy.init = true;
            if (sy.type == "unknown" && LANG == L_PY && op == "=" && rt != "none") { sy.type = rt; sy.inferred = true; return rt; }
            string target = sy.type;
            if (op != "=") {
                string base = op.substr(0, op.size() - 1); string bt = binType(base, target, rt, n->line, n->col);
                if (unk(bt)) return target;
                if (target == "string" && bt == "string") return target;
                assignCompatCompound(target, bt, n); return target;
            }
            if (LANG == L_PY && !unk(target) && !unk(rt) && target != rt && !(isNum(target) && isNum(rt))) {
                diag("warning", "Semantic", n->line, n->col, "variable '" + sy.name + "' changes type from '" + target + "' to '" + rt + "'");
                return rt;
            }
            if (LANG == L_PY && isNum(target) && isNum(rt) && target != rt) { if (target == "int" && rt == "float") { diag("warning", "Semantic", n->line, n->col, "variable '" + sy.name + "' changes type from 'int' to 'float'"); } return rt; }
            assignCompat(target, rt, n->line, n->col, "assignment to '" + sy.name + "'"); return target;
        }
        if (l->kind == "Index" || l->kind == "Member" || (l->kind == "Unary" && l->label == "*")) {
            string lt = expr(l);
            if (op == "=") assignCompat(lt, rt, n->line, n->col, "assignment");
            else { string bt = binType(op.substr(0, op.size() - 1), lt, rt, n->line, n->col); if (!unk(bt) && !(lt == "string" && bt == "string")) assignCompatCompound(lt, bt, n); }
            return lt;
        }
        expr(l); diag("error", "Semantic", n->line, n->col, "left-hand side of assignment is not assignable"); return "unknown";
    }
    void assignCompatCompound(const string& target, const string& bt, NP n) {
        if (unk(target) || target == bt) return;
        if (isNum(target) && isNum(bt)) { if (rankOf(bt) > rankOf(target) && LANG != L_PY) addConv(n->line, bt, target, "implicit", "compound assignment narrowing (implicit cast)"); return; }
        diag("error", "Semantic", n->line, n->col, "type mismatch in compound assignment: '" + target + "' " + n->label + " '" + bt + "'");
    }
    string call(NP n) {
        vector<string> at; for (auto& a : n->kids) at.push_back(expr(a));
        const string& nm = n->label; int s = lookup(nm);
        if (s >= 0 && syms[s].kind == "function") {
            Sym& f = syms[s]; f.uses++; n->sym = s;
            if (at.size() != f.ptypes.size()) { diag("error", "Semantic", n->line, n->col, "function '" + nm + "' expects " + to_string(f.ptypes.size()) + " argument(s) but " + to_string(at.size()) + " given"); return f.ret; }
            for (size_t i = 0; i < at.size(); i++) assignCompat(f.ptypes[i], at[i], n->kids[i]->line, n->kids[i]->col, "argument " + to_string(i + 1) + " of '" + nm + "'");
            return f.ret;
        }
        if (s >= 0) { syms[s].uses++; return "unknown"; }
        if (nm.find('.') != string::npos) {
            string first = nm.substr(0, nm.find('.')); int v = lookup(first);
            if (v >= 0) { syms[v].uses++; return "unknown"; }
        }
        auto it = builtins().find(nm);
        if (it == builtins().end() && nm != "?") {
            if (nm.find('.') != string::npos) return "unknown";
            diag("error", "Semantic", n->line, n->col, "call to undeclared function '" + nm + "'"); return "unknown";
        }
        if (nm == "?") return "unknown";
        const Builtin& b = it->second; int cnt = (int)at.size();
        if (cnt < b.mn || (b.mx >= 0 && cnt > b.mx)) diag("error", "Semantic", n->line, n->col, "wrong number of arguments for '" + nm + "' (" + to_string(cnt) + " given)");
        if (LANG == L_PY && (nm == "int" || nm == "float" || nm == "str" || nm == "bool") && cnt == 1) {
            const string& a = at[0]; string to = normType(nm);
            if (!unk(a) && a != to) { if (a == "list") diag("error", "Semantic", n->line, n->col, "cannot convert 'list' to '" + to + "'"); else addConv(n->line, a, to, "explicit", nm + "() conversion"); }
            return to;
        }
        if (b.ret == "T") return cnt ? at[0] : "unknown";
        if (b.ret == "P") { if (cnt == 2 && isNum(at[0]) && isNum(at[1])) return promote(at[0], at[1], n->line, nm); return "unknown"; }
        if (b.ret == "range") { for (size_t i = 0; i < at.size(); i++) if (!unk(at[i]) && !isIntegral(at[i])) diag("error", "Semantic", n->kids[i]->line, n->kids[i]->col, "range() argument must be an integer, found '" + at[i] + "'"); return "range"; }
        if ((nm == "sqrt" || nm == "pow" || nm == "Math.sqrt" || nm == "math.sqrt" || nm == "Math.pow" || nm == "math.pow") ) {
            for (size_t i = 0; i < at.size(); i++) if (!unk(at[i]) && !isNum(at[i]) && at[i] != "bool") diag("error", "Semantic", n->kids[i]->line, n->kids[i]->col, "argument " + to_string(i + 1) + " of '" + nm + "' must be numeric, found '" + at[i] + "'");
            else if (isIntegral(at[i])) addConv(n->line, at[i], b.ret, "implicit", "argument of '" + nm + "'");
        }
        if ((nm == "strlen" || nm == "len") && cnt == 1 && !unk(at[0]) && at[0] != "string" && !isArr(at[0]) && at[0] != "list" && !(nm == "len" && LANG == L_PY && at[0] == "range"))
            diag("error", "Semantic", n->line, n->col, "'" + nm + "' expects a string or array, found '" + at[0] + "'");
        return b.ret;
    }

    // ----- statements -----
    void hoist(NP n) {
        for (auto& c : n->kids) {
            if (c->kind == "Func") {
                if (scopes.back().count(c->label)) { diag("error", "Semantic", c->line, c->col, "redefinition of function '" + c->label + "'"); continue; }
                int id = declare(c->label, "function", "function", c->line, c->col);
                Sym& s = syms[id]; s.ret = c->extra.empty() ? "unknown" : c->extra; c->sym = id;
                for (auto& p : c->kids) if (p->kind == "Param") s.ptypes.push_back(p->extra);
                s.uses = 1; refreshSig(id);
            } else if (c->kind == "Class") { /* members hoisted when class visited */ }
        }
    }
    void refreshSig(int id) {
        Sym& s = syms[id]; string sig = s.ret + "("; for (size_t i = 0; i < s.ptypes.size(); i++) sig += (i ? "," : "") + s.ptypes[i]; s.type = sig + ")";
    }
    void stmt(NP n) {
        const string& k = n->kind;
        if (k == "Program") { hoist(n); for (auto& c : n->kids) stmt(c); }
        else if (k == "Class") { push("class " + n->label); hoist(n); for (auto& c : n->kids) stmt(c); pop(); }
        else if (k == "Decls") for (auto& c : n->kids) stmt(c);
        else if (k == "VarDecl") varDecl(n);
        else if (k == "Func") func(n);
        else if (k == "Block") { bool sc = n->extra != "py"; if (sc) push("block#" + to_string(++blockCounter)); for (auto& c : n->kids) stmt(c); if (sc) pop(); }
        else if (k == "If") { condCheck(n->kids[0], "if"); for (size_t i = 1; i < n->kids.size(); i++) stmt(n->kids[i]); }
        else if (k == "While") { condCheck(n->kids[0], "while"); loopDepth++; stmt(n->kids[1]); loopDepth--; }
        else if (k == "DoWhile") { loopDepth++; stmt(n->kids[0]); loopDepth--; condCheck(n->kids[1], "do-while"); }
        else if (k == "For") {
            push("for#" + to_string(++blockCounter)); stmt(n->kids[0]);
            if (n->kids[1]->kind != "Empty") condCheck(n->kids[1], "for"); if (n->kids[2]->kind != "Empty") expr(n->kids[2]);
            loopDepth++; stmt(n->kids[3]); loopDepth--; pop();
        }
        else if (k == "ForIn") {
            string it = expr(n->kids[0]); string vt = n->extra;
            if (vt == "auto" || vt == "var") { vt = it == "range" ? "int" : it == "string" ? (LANG == L_PY ? "string" : "char") : isArr(it) ? elemOf(it) : "unknown"; }
            else if (!unk(it) && isArr(it)) assignCompat(vt, elemOf(it), n->line, n->col, "for-each variable");
            bool py = LANG == L_PY; if (!py) push("foreach#" + to_string(++blockCounter));
            auto f = scopes.back().find(n->label);
            if (f == scopes.back().end()) { int id = declare(n->label, vt, "variable", n->line, n->col, n->extra == "auto" || n->extra == "var", true); syms[id].uses = 1; }
            loopDepth++; stmt(n->kids[1]); loopDepth--; if (!py) pop();
        }
        else if (k == "Return") {
            sawRet = true;
            string t = n->kids.empty() ? "void" : expr(n->kids[0]);
            if (curFunc < 0) { diag("error", "Semantic", n->line, n->col, "'return' outside of a function"); return; }
            if (curRet == "unknown") { retSeen.push_back(t); return; }
            if (curRet == "void") { if (!n->kids.empty() && t != "void" && t != "none") diag("error", "Semantic", n->line, n->col, "void function should not return a value"); }
            else if (n->kids.empty()) { if (LANG != L_PY) diag("error", "Semantic", n->line, n->col, "non-void function should return a value of type '" + curRet + "'"); }
            else assignCompat(curRet, t, n->line, n->col, "return value");
        }
        else if (k == "Break" || k == "Continue") { if (loopDepth == 0) diag("error", "Semantic", n->line, n->col, "'" + n->label + "' statement not within a loop"); }
        else if (k == "ExprStmt") expr(n->kids[0]);
    }
    void varDecl(NP n) {
        string ty = n->extra; bool infer = (ty == "auto" || ty == "var");
        NP init = n->kids.empty() ? nullptr : n->kids[0]; string it = "";
        if (init) it = expr(init);
        if (infer) {
            if (!init) { diag("error", "Semantic", n->line, n->col, "cannot deduce type of '" + n->label + "' without an initializer"); ty = "unknown"; }
            else { ty = it == "none" ? "unknown" : it; if (ty == "unknown" || ty == "void") { if (it == "void") diag("error", "Semantic", n->line, n->col, "cannot deduce type from void expression"); } }
        } else if (init) {
            if (init->kind == "ArrayInit" && isArr(ty)) {
                string el = elemOf(ty); for (auto& c : init->kids) assignCompat(el, c->type, c->line, c->col, "array element");
            } else if (isArr(ty) && !isArr(it) && !unk(it) && it != "none") diag("error", "Semantic", n->line, n->col, "cannot initialize array '" + n->label + "' with '" + it + "'");
            else if (init->kind == "ArrayInit" && !isArr(ty) && !unk(ty)) diag("error", "Semantic", n->line, n->col, "cannot initialize '" + ty + "' with a brace list");
            else { if (init->kind == "Literal" && ty == "float" && it == "double" && (LANG == L_C || LANG == L_CPP)) it = "float"; assignCompat(ty, it, n->line, n->col, "initialization of '" + n->label + "'"); }
        }
        if (ty == "void") { diag("error", "Semantic", n->line, n->col, "variable '" + n->label + "' declared with type void"); ty = "unknown"; }
        bool global = scopes.size() == 1; bool arr = isArr(ty);
        int id = declare(n->label, ty, "variable", n->line, n->col, infer || (LANG == L_PY && n->extra == "auto"), init != nullptr || global || arr);
        n->sym = id; n->type = ty;
    }
    void func(NP n) {
        int id = n->sym; if (id < 0) return;
        NP body = (!n->kids.empty() && n->kids.back()->kind == "Block") ? n->kids.back() : nullptr;
        if (!body) return;
        int savedF = curFunc; string savedR = curRet; bool savedS = sawRet; auto savedSeen = retSeen; int savedL = loopDepth;
        curFunc = id; curRet = syms[id].ret; sawRet = false; retSeen.clear(); loopDepth = 0;
        push(n->label + "()");
        for (auto& p : n->kids) if (p->kind == "Param") { if (p->label.empty()) continue; int pid = declare(p->label, p->extra, "variable", p->line, p->col, false, true); syms[pid].isParam = true; syms[pid].uses = 1; p->sym = pid; p->type = p->extra; }
        if (n->label == "main" && LANG != L_PY && LANG != L_JAVA && syms[id].ret != "int") diag("warning", "Semantic", n->line, n->col, "'main' should return int");
        for (auto& c : body->kids) stmt(c);
        pop();
        if (syms[id].ret == "unknown") {   // Python return type inference
            string r = "void"; for (auto& t : retSeen) if (t != "void" && t != "none") { r = t; break; }
            for (auto& t : retSeen) if (t != "void" && !unk(t) && !unk(r) && t != r && !(isNum(t) && isNum(r)) && t != "none") diag("warning", "Semantic", n->line, n->col, "function '" + n->label + "' returns inconsistent types '" + r + "' and '" + t + "'");
            for (auto& t : retSeen) if (isNum(t) && isNum(r) && rankOf(t) > rankOf(r)) r = t;
            syms[id].ret = r; syms[id].inferred = true; refreshSig(id); n->type = r;
        } else {
            n->type = syms[id].ret;
            if (syms[id].ret != "void" && !sawRet && n->label != "main") diag("warning", "Semantic", n->line, n->col, "non-void function '" + n->label + "' has no return statement");
        }
        curFunc = savedF; curRet = savedR; sawRet = savedS; retSeen = savedSeen; loopDepth = savedL;
    }
    void run(NP root) { push("global"); stmt(root); pop(); }
};

// ----------------------------------------------------------------------------
//  JSON output
// ----------------------------------------------------------------------------
static int nodeCount = 0;
static void astJson(NP n, string& o) {
    nodeCount++;
    o += "{\"kind\":\"" + esc(n->kind) + "\",\"label\":\"" + esc(n->label) + "\",\"type\":\"" + esc(n->type.empty() ? n->extra : n->type) + "\",\"line\":" + to_string(n->line) + ",\"children\":[";
    bool f = true; for (auto& c : n->kids) { if (!c) continue; if (!f) o += ","; f = false; astJson(c, o); } o += "]}";
}
static string analyze(Lang lang, const string& src) {
    auto t0 = chrono::steady_clock::now();
    LANG = lang; DIAGS.clear(); nodeCount = 0;
    Lexer lx; lx.src = src; lx.run();
    Parser ps; ps.t = lx.out; NP root = ps.program();
    Checker ck; ck.run(root);
    int errs = 0, warns = 0; for (auto& d : DIAGS) (d.sev == "error" ? errs : warns)++;
    sort(DIAGS.begin(), DIAGS.end(), [](const Diag& a, const Diag& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
    string o = "{\"tokens\":[";
    for (size_t i = 0; i < lx.out.size(); i++) { auto& t = lx.out[i]; if (i) o += ","; string k = t.k; if (k == "nl") k = "newline";
        o += "{\"kind\":\"" + k + "\",\"text\":\"" + esc(t.s) + "\",\"line\":" + to_string(t.line) + ",\"col\":" + to_string(t.col) + "}"; }
    o += "],\"ast\":"; astJson(root, o);
    o += ",\"symbols\":[";
    for (size_t i = 0; i < ck.syms.size(); i++) { auto& s = ck.syms[i]; if (i) o += ",";
        o += "{\"name\":\"" + esc(s.name) + "\",\"type\":\"" + esc(s.type) + "\",\"kind\":\"" + s.kind + "\",\"scope\":\"" + esc(s.scope) + "\",\"level\":" + to_string(s.level) +
             ",\"line\":" + to_string(s.line) + ",\"inferred\":" + (s.inferred ? "true" : "false") + ",\"uses\":" + to_string(s.uses) + ",\"param\":" + (s.isParam ? "true" : "false") + "}"; }
    o += "],\"conversions\":[";
    for (size_t i = 0; i < ck.convs.size(); i++) { auto& c = ck.convs[i]; if (i) o += ",";
        o += "{\"line\":" + to_string(c.line) + ",\"from\":\"" + esc(c.from) + "\",\"to\":\"" + esc(c.to) + "\",\"kind\":\"" + c.kind + "\",\"note\":\"" + esc(c.note) + "\"}"; }
    o += "],\"diagnostics\":[";
    for (size_t i = 0; i < DIAGS.size(); i++) { auto& d = DIAGS[i]; if (i) o += ",";
        o += "{\"severity\":\"" + d.sev + "\",\"phase\":\"" + d.phase + "\",\"line\":" + to_string(d.line) + ",\"col\":" + to_string(d.col) + ",\"message\":\"" + esc(d.msg) + "\"}"; }
    double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
    char b[64]; snprintf(b, 64, "%.2f", ms);
    const char* ln[] = {"C", "C++", "Java", "Python"};
    o += "],\"stats\":{\"language\":\"" + string(ln[lang]) + "\",\"tokens\":" + to_string(lx.out.size()) + ",\"nodes\":" + to_string(nodeCount) + ",\"symbols\":" + to_string(ck.syms.size()) +
         ",\"conversions\":" + to_string(ck.convs.size()) + ",\"errors\":" + to_string(errs) + ",\"warnings\":" + to_string(warns) + ",\"ms\":" + b + "}}";
    return o;
}
static Lang langFrom(const string& s, Lang def = L_CPP) {
    if (s == "c") return L_C; if (s == "cpp" || s == "c++" || s == "cc") return L_CPP; if (s == "java") return L_JAVA; if (s == "py" || s == "python") return L_PY; return def;
}

// ----------------------------------------------------------------------------
//  HTTP server (single file backend, serves web/ + REST API)
// ----------------------------------------------------------------------------
static string readFile(const string& p) { ifstream f(p, ios::binary); if (!f) return ""; stringstream ss; ss << f.rdbuf(); return ss.str(); }
static void sendAll(int fd, const string& s) { size_t off = 0; while (off < s.size()) { int n = (int)send(fd, s.data() + off, (int)(s.size() - off), 0); if (n <= 0) break; off += n; } }
static void respond(int fd, int code, const string& ctype, const string& body) {
    string st = code == 200 ? "OK" : code == 404 ? "Not Found" : "Bad Request";
    sendAll(fd, "HTTP/1.1 " + to_string(code) + " " + st + "\r\nContent-Type: " + ctype + "\r\nContent-Length: " + to_string(body.size()) +
               "\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: *\r\nConnection: close\r\n\r\n" + body);
}
static void serve(int port) {
#ifdef _WIN32
    WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    int s = (int)socket(AF_INET, SOCK_STREAM, 0); int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (SOCKOPT_T)&one, sizeof one);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = INADDR_ANY; a.sin_port = htons(port);
    if (bind(s, (sockaddr*)&a, sizeof a) < 0 || listen(s, 16) < 0) { perror("bind/listen"); exit(1); }
    printf("MiniType running  ->  http://localhost:%d\n", port); fflush(stdout);
    while (true) {
        int c = (int)accept(s, nullptr, nullptr); if (c < 0) continue;
        string req; char buf[8192]; size_t hend = string::npos;
        while (hend == string::npos) { int n = (int)recv(c, buf, (int)sizeof buf, 0); if (n <= 0) break; req.append(buf, n); hend = req.find("\r\n\r\n"); if (req.size() > (1 << 22)) break; }
        if (hend == string::npos) { CLOSESOCK(c); continue; }
        string head = req.substr(0, hend), body = req.substr(hend + 4);
        string lower = head; for (auto& ch : lower) ch = tolower(ch);
        size_t cl = 0; size_t p = lower.find("content-length:"); if (p != string::npos) cl = strtoul(lower.c_str() + p + 15, nullptr, 10);
        while (body.size() < cl) { int n = (int)recv(c, buf, (int)sizeof buf, 0); if (n <= 0) break; body.append(buf, n); }
        istringstream rl(head); string method, path; rl >> method >> path;
        string query; size_t q = path.find('?'); if (q != string::npos) { query = path.substr(q + 1); path = path.substr(0, q); }
        if (method == "OPTIONS") respond(c, 200, "text/plain", "");
        else if (method == "POST" && path == "/api/analyze") {
            string lang = "cpp"; size_t lp = query.find("lang="); if (lp != string::npos) { lang = query.substr(lp + 5); lang = lang.substr(0, lang.find('&')); }
            respond(c, 200, "application/json", analyze(langFrom(lang), body));
        } else if (method == "GET" && (path == "/" || path == "/index.html")) {
            string h = readFile("web/index.html"); if (h.empty()) h = readFile("../web/index.html");
            if (h.empty()) respond(c, 404, "text/plain", "web/index.html not found (run from project folder)"); else respond(c, 200, "text/html; charset=utf-8", h);
        } else if (method == "GET" && path == "/api/health") respond(c, 200, "application/json", "{\"ok\":true}");
        else respond(c, 404, "text/plain", "not found");
        CLOSESOCK(c);
    }
}

int main(int argc, char** argv) {
    string file, lang; int port = 8080; bool srv = false;
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        if (a == "--serve") { srv = true; if (i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) port = atoi(argv[++i]); }
        else if (a == "--file" && i + 1 < argc) file = argv[++i];
        else if (a == "--lang" && i + 1 < argc) lang = argv[++i];
    }
    if (srv || file.empty()) { serve(port); return 0; }
    string src = readFile(file); if (src.empty()) { fprintf(stderr, "cannot read %s\n", file.c_str()); return 1; }
    Lang l = L_CPP; string ext = file.substr(file.find_last_of('.') + 1);
    l = langFrom(lang.empty() ? ext : lang);
    puts(analyze(l, src).c_str());
    return 0;
}
