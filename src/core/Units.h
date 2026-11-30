#pragma once
#include <QString>

namespace Units {
// Pick a readable length unit for a value in metres: returns value in that unit.
struct Scaled { double value; QString unit; double factor; };
Scaled length(double metres);
Scaled reciprocal(double perMetre);
QString formatLength(double metres, int precision = 3);
QString formatReciprocal(double perMetre, int precision = 3);
QString formatTime(double seconds);
// "Nice" scale-bar length (1, 2, 5 × 10^n) not exceeding target.
double niceNumber(double target);
}
