#pragma once
// Eigenvalues and eigenvectors of a symmetric 3x3 matrix by cyclic Jacobi rotations: the one copy the modeling code
// shares (the best rotation of the shape-keeping deform in Modeling/Deform.cpp and the plane meeting point of the dual
// contouring in Modeling/Volume.cpp). Written from the textbook Jacobi eigenvalue method (each rotation zeroes one
// off-diagonal entry, with the smaller rotation angle chosen for stability). Our own code.
#include <cmath>
#include <utility>

namespace okay {

/// Diagonalise the symmetric `A` in place: on return `w` holds the eigenvalues, largest first, and the columns of `V`
/// the matching unit eigenvectors (V[k][i] is entry k of vector i). At most 32 sweeps.
inline void SymmetricEigen3(double A[3][3], double w[3], double V[3][3]) {
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) V[i][j] = i == j ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 32; ++sweep) {
        const double off = A[0][1] * A[0][1] + A[0][2] * A[0][2] + A[1][2] * A[1][2];
        if (off < 1e-30) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::fabs(A[p][q]) < 1e-300) continue;
                const double theta = (A[q][q] - A[p][p]) / (2.0 * A[p][q]);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < 3; ++k) {   // A = J^T A J
                    const double akp = A[k][p], akq = A[k][q];
                    A[k][p] = c * akp - s * akq; A[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = A[p][k], aqk = A[q][k];
                    A[p][k] = c * apk - s * aqk; A[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = V[k][p], vkq = V[k][q];
                    V[k][p] = c * vkp - s * vkq; V[k][q] = s * vkp + c * vkq;
                }
            }
    }
    for (int i = 0; i < 3; ++i) w[i] = A[i][i];
    for (int i = 0; i < 2; ++i)   // largest first
        for (int j = i + 1; j < 3; ++j)
            if (w[j] > w[i]) { std::swap(w[i], w[j]); for (int k = 0; k < 3; ++k) std::swap(V[k][i], V[k][j]); }
}

} // namespace okay
