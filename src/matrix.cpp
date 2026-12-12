#include "matrix.h"

#include <math.h>
#include <utility>

Matrix multiply(const Matrix& a, const Matrix& b)
{
    Matrix result;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            for (int i = 0; i < 4; ++i)
                result.at[row][column] += a.at[row][i] * b.at[i][column];
    return result;
}

// Gauss-Jordan elimination: write the matrix and the identity matrix side by side, then
// turn the left half into the identity. The right half is then the inverse.
bool invert(const Matrix& matrix, Matrix& inverse)
{
    double work[4][8];
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
        {
            work[row][column] = matrix.at[row][column];
            work[row][column + 4] = row == column ? 1 : 0;
        }

    for (int column = 0; column < 4; ++column)
    {
        // Use the row with the largest number here; it gives the smallest rounding errors.
        int best = column;
        for (int row = column + 1; row < 4; ++row)
            if (fabs(work[row][column]) > fabs(work[best][column])) best = row;
        if (work[best][column] == 0) return false;
        std::swap(work[best], work[column]);

        const double divisor = work[column][column];
        for (double& value : work[column]) value /= divisor;

        for (int row = 0; row < 4; ++row)
        {
            if (row == column) continue;
            const double factor = work[row][column];
            for (int i = 0; i < 8; ++i) work[row][i] -= factor * work[column][i];
        }
    }

    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            inverse.at[row][column] = work[row][column + 4];
    return true;
}
