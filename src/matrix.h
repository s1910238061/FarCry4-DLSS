// The little bit of matrix arithmetic the mod needs.
//
// A 4x4 matrix describes a camera: multiplied with a place in the world it gives the place
// on the screen. The inverse goes the other way, from the screen back into the world.
#pragma once

struct Matrix
{
    double at[4][4] = {};
};

Matrix multiply(const Matrix& a, const Matrix& b);

// Returns false if the matrix cannot be inverted.
bool invert(const Matrix& matrix, Matrix& inverse);
