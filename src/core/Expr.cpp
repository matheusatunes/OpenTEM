#include "Expr.h"
#include <cmath>
#include <functional>
#include <map>

struct Expr::Node {
    enum Kind { Num, Var, Neg, Not, Bin, Call } kind = Num;
    double value = 0;
    int var = -1;
    QString op;  // Bin: + - * / % ^ < > <= >= == != && || ; Call: function name
    std::vector<std::unique_ptr<Node>> kids;
};

Expr::~Expr() = default;

namespace {

using NodeP = std::unique_ptr<Expr::Node>;

struct FnInfo { int minArgs, maxArgs; };  // maxArgs -1 = variadic
const std::map<QString, FnInfo>& functions() {
    static const std::map<QString, FnInfo> f = {
        {"sin", {1, 1}}, {"cos", {1, 1}}, {"tan", {1, 1}}, {"asin", {1, 1}}, {"acos", {1, 1}}, {"atan", {1, 1}},
        {"atan2", {2, 2}}, {"sqrt", {1, 1}}, {"exp", {1, 1}}, {"ln", {1, 1}}, {"log", {1, 1}}, {"log10", {1, 1}},
        {"log2", {1, 1}}, {"abs", {1, 1}}, {"sign", {1, 1}}, {"floor", {1, 1}}, {"ceil", {1, 1}}, {"round", {1, 1}},
        {"min", {1, -1}}, {"max", {1, -1}}, {"clamp", {3, 3}}, {"pow", {2, 2}}, {"if", {3, 3}}, {"step", {1, 1}},
        {"ramp", {5, 5}}, {"interp", {3, -1}}, {"steps", {3, -1}}};
    return f;
}

class Parser {
public:
    Parser(const QString& s, const QStringList& vars) : m_s(s), m_vars(vars) {}
    NodeP run(QString* err) {
        try {
            NodeP n = orExpr();
            skip();
            if (m_i < m_s.size()) fail(QString("unexpected “%1”").arg(m_s[m_i]));
            return n;
        } catch (const QString& e) {
            if (err) *err = e;
            return nullptr;
        }
    }

private:
    const QString& m_s;
    const QStringList& m_vars;
    int m_i = 0;

    [[noreturn]] void fail(const QString& what) const { throw QString("%1 (at character %2)").arg(what).arg(m_i + 1); }
    void skip() { while (m_i < m_s.size() && m_s[m_i].isSpace()) ++m_i; }
    bool eat(const QString& tok) {
        skip();
        if (m_s.mid(m_i, tok.size()) == tok) {
            m_i += tok.size();
            return true;
        }
        return false;
    }
    static NodeP bin(const QString& op, NodeP a, NodeP b) {
        auto n = std::make_unique<Expr::Node>();
        n->kind = Expr::Node::Bin;
        n->op = op;
        n->kids.push_back(std::move(a));
        n->kids.push_back(std::move(b));
        return n;
    }
    NodeP orExpr() {
        NodeP a = andExpr();
        while (eat("||")) a = bin("||", std::move(a), andExpr());
        return a;
    }
    NodeP andExpr() {
        NodeP a = cmpExpr();
        while (eat("&&")) a = bin("&&", std::move(a), cmpExpr());
        return a;
    }
    NodeP cmpExpr() {
        NodeP a = addExpr();
        for (const char* op : {"<=", ">=", "==", "!=", "<", ">"})
            if (eat(op)) return bin(op, std::move(a), addExpr());
        return a;
    }
    NodeP addExpr() {
        NodeP a = mulExpr();
        for (;;) {
            if (eat("+")) a = bin("+", std::move(a), mulExpr());
            else if (eat("-")) a = bin("-", std::move(a), mulExpr());
            else return a;
        }
    }
    NodeP mulExpr() {
        NodeP a = unary();
        for (;;) {
            if (eat("*")) a = bin("*", std::move(a), unary());
            else if (eat("/")) a = bin("/", std::move(a), unary());
            else if (eat("%")) a = bin("%", std::move(a), unary());
            else return a;
        }
    }
    NodeP unary() {
        if (eat("-")) {
            auto n = std::make_unique<Expr::Node>();
            n->kind = Expr::Node::Neg;
            n->kids.push_back(unary());
            return n;
        }
        if (eat("+")) return unary();
        skip();
        if (m_i < m_s.size() && m_s[m_i] == '!' && m_s.mid(m_i, 2) != "!=") {
            ++m_i;
            auto n = std::make_unique<Expr::Node>();
            n->kind = Expr::Node::Not;
            n->kids.push_back(unary());
            return n;
        }
        return power();
    }
    NodeP power() {
        NodeP a = primary();
        if (eat("^")) return bin("^", std::move(a), unary());  // right-associative, binds tighter than unary minus on the left
        return a;
    }
    NodeP primary() {
        skip();
        if (m_i >= m_s.size()) fail("expression ends too early");
        const QChar c = m_s[m_i];
        if (c == '(') {
            ++m_i;
            NodeP n = orExpr();
            if (!eat(")")) fail("missing “)”");
            return n;
        }
        if (c.isDigit() || c == '.') {
            int j = m_i;
            while (j < m_s.size() && (m_s[j].isDigit() || m_s[j] == '.')) ++j;
            if (j < m_s.size() && (m_s[j] == 'e' || m_s[j] == 'E')) {
                int k = j + 1;
                if (k < m_s.size() && (m_s[k] == '+' || m_s[k] == '-')) ++k;
                if (k < m_s.size() && m_s[k].isDigit()) {
                    j = k;
                    while (j < m_s.size() && m_s[j].isDigit()) ++j;
                }
            }
            bool ok = false;
            const double v = m_s.mid(m_i, j - m_i).toDouble(&ok);
            if (!ok) fail("bad number");
            m_i = j;
            auto n = std::make_unique<Expr::Node>();
            n->value = v;
            return n;
        }
        if (c.isLetter() || c == '_') {
            int j = m_i;
            while (j < m_s.size() && (m_s[j].isLetterOrNumber() || m_s[j] == '_')) ++j;
            const QString id = m_s.mid(m_i, j - m_i);
            m_i = j;
            if (eat("(")) {
                auto it = functions().find(id.toLower());
                if (it == functions().end()) fail(QString("unknown function “%1”").arg(id));
                auto n = std::make_unique<Expr::Node>();
                n->kind = Expr::Node::Call;
                n->op = id.toLower();
                if (!eat(")")) {
                    do n->kids.push_back(orExpr());
                    while (eat(","));
                    if (!eat(")")) fail(QString("missing “)” after the arguments of %1").arg(id));
                }
                const int na = int(n->kids.size());
                if (na < it->second.minArgs || (it->second.maxArgs >= 0 && na > it->second.maxArgs))
                    fail(QString("%1() takes %2 argument(s), got %3").arg(id).arg(it->second.minArgs).arg(na));
                if ((n->op == "interp" || n->op == "steps") && na % 2 == 0) fail(QString("%1(t, t0, v0, t1, v1, …) needs time/value pairs").arg(id));
                return n;
            }
            const int vi = int(m_vars.indexOf(id));
            if (vi >= 0) {
                auto n = std::make_unique<Expr::Node>();
                n->kind = Expr::Node::Var;
                n->var = vi;
                return n;
            }
            auto n = std::make_unique<Expr::Node>();
            if (id == "pi") n->value = M_PI;
            else if (id == "e") n->value = M_E;
            else fail(QString("unknown name “%1” (variables: %2)").arg(id, m_vars.join(", ")));
            return n;
        }
        fail(QString("unexpected “%1”").arg(c));
    }
};

double evalNode(const Expr::Node& n, const double* v) {
    switch (n.kind) {
    case Expr::Node::Num: return n.value;
    case Expr::Node::Var: return v[n.var];
    case Expr::Node::Neg: return -evalNode(*n.kids[0], v);
    case Expr::Node::Not: return evalNode(*n.kids[0], v) == 0 ? 1 : 0;
    case Expr::Node::Bin: {
        const QString& op = n.op;
        if (op == "&&") return (evalNode(*n.kids[0], v) != 0 && evalNode(*n.kids[1], v) != 0) ? 1 : 0;
        if (op == "||") return (evalNode(*n.kids[0], v) != 0 || evalNode(*n.kids[1], v) != 0) ? 1 : 0;
        const double a = evalNode(*n.kids[0], v), b = evalNode(*n.kids[1], v);
        if (op == "+") return a + b;
        if (op == "-") return a - b;
        if (op == "*") return a * b;
        if (op == "/") return a / b;
        if (op == "%") return std::fmod(a, b);
        if (op == "^") return std::pow(a, b);
        if (op == "<") return a < b;
        if (op == ">") return a > b;
        if (op == "<=") return a <= b;
        if (op == ">=") return a >= b;
        if (op == "==") return a == b;
        if (op == "!=") return a != b;
        return std::nan("");
    }
    case Expr::Node::Call: {
        const QString& f = n.op;
        const auto& k = n.kids;
        auto A = [&](size_t i) { return evalNode(*k[i], v); };
        if (f == "if") return A(0) != 0 ? A(1) : A(2);
        if (f == "min" || f == "max") {
            double r = A(0);
            for (size_t i = 1; i < k.size(); ++i) r = f == "min" ? std::min(r, A(i)) : std::max(r, A(i));
            return r;
        }
        if (f == "interp" || f == "steps") {
            const double t = A(0);
            const size_t np = (k.size() - 1) / 2;
            std::vector<double> ts(np), vs(np);
            for (size_t i = 0; i < np; ++i) { ts[i] = A(1 + 2 * i); vs[i] = A(2 + 2 * i); }
            if (t <= ts[0]) return vs[0];
            for (size_t i = 1; i < np; ++i)
                if (t < ts[i]) {
                    if (f == "steps") return vs[i - 1];
                    const double d = ts[i] - ts[i - 1];
                    return d > 0 ? vs[i - 1] + (vs[i] - vs[i - 1]) * (t - ts[i - 1]) / d : vs[i];
                }
            return vs[np - 1];
        }
        if (f == "ramp") {
            const double t = A(0), t0 = A(1), t1 = A(2), v0 = A(3), v1 = A(4);
            if (t <= t0) return v0;
            if (t >= t1) return v1;
            return v0 + (v1 - v0) * (t - t0) / (t1 - t0);
        }
        const double x = A(0);
        if (f == "sin") return std::sin(x);
        if (f == "cos") return std::cos(x);
        if (f == "tan") return std::tan(x);
        if (f == "asin") return std::asin(x);
        if (f == "acos") return std::acos(x);
        if (f == "atan") return std::atan(x);
        if (f == "atan2") return std::atan2(x, A(1));
        if (f == "sqrt") return std::sqrt(x);
        if (f == "exp") return std::exp(x);
        if (f == "ln" || f == "log") return std::log(x);
        if (f == "log10") return std::log10(x);
        if (f == "log2") return std::log2(x);
        if (f == "abs") return std::fabs(x);
        if (f == "sign") return x > 0 ? 1 : x < 0 ? -1 : 0;
        if (f == "floor") return std::floor(x);
        if (f == "ceil") return std::ceil(x);
        if (f == "round") return std::round(x);
        if (f == "clamp") return std::clamp(x, A(1), A(2));
        if (f == "pow") return std::pow(x, A(1));
        if (f == "step") return x >= 0 ? 1 : 0;
        return std::nan("");
    }
    }
    return std::nan("");
}

}  // namespace

std::unique_ptr<Expr> Expr::parse(const QString& text, const QStringList& vars, QString* err) {
    if (text.trimmed().isEmpty()) {
        if (err) *err = "empty expression";
        return nullptr;
    }
    Parser p(text, vars);
    NodeP root = p.run(err);
    if (!root) return nullptr;
    std::unique_ptr<Expr> e(new Expr);
    e->m_root = std::move(root);
    return e;
}

double Expr::eval(const double* values) const { return evalNode(*m_root, values); }

QString exprHelpHtml() {
    return "<b>Variables</b>: <code>t</code> = seconds on the log timeline (the video start is placed on it in "
           "<i>Synchronisation</i>), <code>t_min</code>, <code>t_h</code>, and the symbols of the channels above.<br>"
           "<b>Operators</b>: <code>+ - * / % ^</code>, <code>&lt; &gt; &lt;= &gt;= == !=</code>, <code>&amp;&amp; || !</code><br>"
           "<b>Functions</b>: <code>min max clamp abs sqrt exp ln log10 pow sin cos floor ceil round step</code>, "
           "<code>if(cond, a, b)</code>,<br><code>ramp(t, t0, t1, v0, v1)</code> — linear from v0 to v1 between t0 and t1, held outside,<br>"
           "<code>interp(t, t0, v0, t1, v1, …)</code> — straight lines through your hand-written points,<br>"
           "<code>steps(t, t0, v0, t1, v1, …)</code> — value v<sub>i</sub> from t<sub>i</sub> on.<br>"
           "<b>Examples</b>: <code>min(25 + 2*t, 1200)</code> · <code>interp(t, 0, 25, 60, 300, 120, 300, 300, 800)</code> · "
           "<code>flux * t</code> (with a channel <i>flux</i> above) · <code>if(t &lt; 600, 25 + t, 625)</code>";
}

QString exprTutorialHtml() {
    return "<div style='max-width:560px'>"
           "<p><b>How to write a log with expressions</b></p>"
           "<p><b>1. One row = one quantity.</b> Give it a <i>Name</i> (shown in plots), a short <i>Symbol</i> (used in the label "
           "and in later rows, e.g. <code>T</code>, <code>dose</code>) and a <i>Unit</i> (°C, dpa, ions/cm², …).</p>"
           "<p><b>2. The expression is a formula of <code>t</code></b> = seconds on the log timeline. "
           "<code>t = 0</code> is where your log starts; the video is placed on this timeline in <i>Synchronisation</i> "
           "(by default the video starts at t = 0). Also available: <code>t_min</code> (minutes) and <code>t_h</code> (hours).</p>"
           "<p><b>3. Typical recipes</b></p>"
           "<table cellspacing='4'>"
           "<tr><td>Linear ramp, capped</td><td><code>min(25 + 2*t, 1200)</code></td></tr>"
           "<tr><td>Ramp in °C/min</td><td><code>25 + 10*t_min</code></td></tr>"
           "<tr><td>Hand-written notes<br>(time, value pairs)</td><td><code>interp(t, 0,25, 60,150, 300,600)</code><br>"
           "straight lines between your points; held before the first and after the last</td></tr>"
           "<tr><td>Set-points that jump</td><td><code>steps(t, 0,25, 120,300, 240,500)</code></td></tr>"
           "<tr><td>Heat, hold, cool</td><td><code>if(t &lt; 600, 25 + 2*t, if(t &lt; 1200, 1225, 1225 - (t-1200)))</code></td></tr>"
           "<tr><td>Ramp between two times</td><td><code>ramp(t, 60, 360, 25, 625)</code></td></tr>"
           "<tr><td>Dose from a constant flux</td><td>row 1 <code>flux</code> = <code>1e12</code>; row 2 <code>dpa</code> = <code>flux * t * 1e-15</code></td></tr>"
           "<tr><td>Beam on only 0–300 s</td><td><code>if(t &gt;= 0 &amp;&amp; t &lt; 300, 1e12, 0)</code></td></tr>"
           "</table>"
           "<p><b>4. Rows can use the rows above them</b> by their symbol (e.g. <code>dpa</code> uses <code>flux</code>).</p>"
           "<p><b>5. Check the preview</b> below the table (it shows the selected row) — errors are explained in red, with the "
           "character position. <i>Examples ▾</i> fills in complete recipes; <i>Save…</i> keeps a definition (.bvlog) to reuse.</p>"
           "<p style='color:#8a98ad'>Operators: + − * / % ^ (power), &lt; &gt; &lt;= &gt;= == !=, &amp;&amp; || !. "
           "Numbers like 1e12. Functions: min max clamp abs sqrt exp ln log10 pow sin cos floor ceil round step if ramp interp steps.</p>"
           "</div>";
}
