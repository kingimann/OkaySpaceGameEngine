#pragma once
// A sparse symmetric matrix in compressed rows and the Jacobi-preconditioned conjugate gradient solver for it: the one
// copy the engine's least-squares and Laplacian solves share (the picture-wrap flattening in UVUnwrap.cpp, the
// shape-keeping deform in Modeling/Deform.cpp and the heat-diffusion skin weights in Modeling/GuidedRig.cpp). Moved here unchanged from UVUnwrap.cpp. Written from the textbook
// conjugate gradient method (Hestenes and Stiefel 1952) with a diagonal preconditioner; our own code.
#include <cmath>
#include <vector>

namespace okay::sparse {

/// Sparse symmetric matrix (CSR): row i's entries are col/val[start[i] .. start[i+1]).
struct Csr {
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

/// Jacobi-preconditioned conjugate gradient for a symmetric positive definite A: x is the start guess and the answer.
/// Stops when the residual is under `tol` times |b| or after `maxIter` rounds. False if it didn't converge to something finite.
inline bool SolveCG(const Csr& A, const std::vector<double>& b, std::vector<double>& x, int maxIter, double tol) {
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

} // namespace okay::sparse
