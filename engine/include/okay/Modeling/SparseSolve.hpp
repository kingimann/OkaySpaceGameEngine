#pragma once
// A sparse symmetric matrix in rows (CSR: each row's columns and values) and a Jacobi-preconditioned conjugate gradient
// solver for it. One home for both: the picture wrap's least-squares conformal map (UVUnwrap.cpp) and the heat-diffusion
// skin weights (GuidedRig.cpp) solve with it. Written from the textbook conjugate gradient method (Hestenes and Stiefel
// 1952; the preconditioned form as in Shewchuk, "An Introduction to the Conjugate Gradient Method Without the Agonizing
// Pain", 1994). Our own code.
#include <cmath>
#include <vector>

namespace okay::modeling {

/// Rows `start[i]..start[i+1]` of `col` and `val` hold row i's entries. `n` rows.
struct SparseMatrix {
    int n = 0;
    std::vector<int> start, col;
    std::vector<double> val;
    void Mul(const std::vector<double>& x, std::vector<double>& y) const {
        y.assign(n, 0.0);
        for (int i = 0; i < n; ++i) {
            double s = 0;
            for (int k = start[i]; k < start[i + 1]; ++k) s += val[k] * x[col[k]];
            y[i] = s;
        }
    }
};

/// Solve A x = b (A symmetric positive definite) from the start value in `x`, until the residual is below `tol` times
/// |b| or `maxIter` steps. False if the result is not finite.
inline bool SolveCG(const SparseMatrix& A, const std::vector<double>& b, std::vector<double>& x, int maxIter, double tol) {
    const int n = A.n;
    std::vector<double> diag(n, 1.0);
    for (int i = 0; i < n; ++i)
        for (int k = A.start[i]; k < A.start[i + 1]; ++k)
            if (A.col[k] == i && std::fabs(A.val[k]) > 1e-300) diag[i] = A.val[k];
    std::vector<double> r(n), z(n), p(n), Ap(n);
    A.Mul(x, Ap);
    double bn = 0;
    for (int i = 0; i < n; ++i) { r[i] = b[i] - Ap[i]; bn += b[i] * b[i]; }
    if (bn < 1e-300) bn = 1;
    for (int i = 0; i < n; ++i) { z[i] = r[i] / diag[i]; p[i] = z[i]; }
    double rz = 0;
    for (int i = 0; i < n; ++i) rz += r[i] * z[i];
    for (int it = 0; it < maxIter; ++it) {
        double rr = 0;
        for (int i = 0; i < n; ++i) rr += r[i] * r[i];
        if (rr <= tol * tol * bn) break;
        A.Mul(p, Ap);
        double pAp = 0;
        for (int i = 0; i < n; ++i) pAp += p[i] * Ap[i];
        if (!(std::fabs(pAp) > 1e-300)) break;
        const double alpha = rz / pAp;
        for (int i = 0; i < n; ++i) { x[i] += alpha * p[i]; r[i] -= alpha * Ap[i]; }
        double rzNew = 0;
        for (int i = 0; i < n; ++i) { z[i] = r[i] / diag[i]; rzNew += r[i] * z[i]; }
        const double beta = rzNew / rz;
        rz = rzNew;
        for (int i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
    }
    for (double v : x) if (!std::isfinite(v)) return false;
    return true;
}

} // namespace okay::modeling
