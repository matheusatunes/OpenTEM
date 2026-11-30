#pragma once
// Small math-expression engine for hand-made in situ logs ("T = min(25 + 2*t, 1200)").
// Pure arithmetic (no I/O, no code execution): numbers, variables, + - * / % ^, comparisons,
// && || !, parentheses and functions:
//   sin cos tan asin acos atan atan2 sqrt exp ln log log10 log2 abs sign floor ceil round
//   min(a, b, …) max(a, b, …) clamp(x, lo, hi) pow(a, b) if(cond, a, b) step(x)
//   ramp(t, t0, t1, v0, v1)          linear from v0 at t0 to v1 at t1, held outside
//   interp(t, t0, v0, t1, v1, …)     piecewise linear through hand-written points, held outside
//   steps(t, t0, v0, t1, v1, …)      piecewise constant: v_i from t_i on
// Constants: pi, e.
#include <QString>
#include <QStringList>
#include <memory>
#include <vector>

class Expr {
public:
    ~Expr();
    // `vars`: variable names in the order their values are passed to eval().
    static std::unique_ptr<Expr> parse(const QString& text, const QStringList& vars, QString* err);
    double eval(const double* values) const;
    struct Node;

private:
    Expr() = default;
    std::unique_ptr<Node> m_root;
};

// Functions and constants for the help text.
QString exprHelpHtml();
// Step-by-step tutorial (hover notes).
QString exprTutorialHtml();
