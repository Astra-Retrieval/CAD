// The only place tolerance literals may appear (ARCHITECTURE.md 1.2).
// Internal units: millimetre, radian, kilogram.
#pragma once

namespace astra::tol {

// OCCT Precision::Confusion(). The B-rep tolerance floor. Never changed.
inline constexpr double kKernelLinear = 1e-7;
// Modeling tolerance, 1e-6 m: model-level "same thing" comparisons.
inline constexpr double kModelLinear = 1e-3;
// Parallel / perpendicular / tangent classification above the kernel.
inline constexpr double kModelAngular = 1e-9;
// Sketch and assembly solver convergence (scaled residual).
inline constexpr double kSolverResidual = 1e-10;
// Golden-model relative tolerance for volume and area.
inline constexpr double kGoldenRelative = 1e-6;

}  // namespace astra::tol
