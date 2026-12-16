# ANTsRCore 0.11.0

## Breaking changes

* `+`, `-`, `*` and `^` on an integer image (`unsigned int` or
  `unsigned char`) are now computed in double and return a `float` image (a
  `double` image when the other operand is a `double` image), as `/`, `%%`
  and `%/%` have since 0.9.0 (#242, #193). Before, the numeric was
  converted to the pixel type first and results wrapped around:
  `img * 0.5` gave `0` for `img == 1`, `0 - 1` gave `255` and `200 + 200`
  gave `144` on an `unsigned char` image. Cast the result with
  `antsImageClone(x, "unsigned char")` if you need an integer image back.
  The Math group (`sqrt`, `log`, ...) still keeps the integer pixel type.
* `&` and `|` on integer images are logical, not bitwise: every non-zero
  value is `TRUE` and the result is 0 or 1 (#241, fixes #194). Before,
  `2 & 1` gave `0`, `lab | FALSE` returned the label, and on an
  `unsigned char` image a numeric operand of `256` or `0.5` counted as
  `FALSE`.

## Bug fixes

* Comparing an integer image with a numeric compares with the numeric as a
  double (#240, fixes #195). It was converted to the pixel type first, so
  `img < 2.5` was `FALSE` and `img == 2.5` was `TRUE` for `img == 2`, and a
  negative numeric was cast to unsigned. Float and double images still
  compare in their own type.
* Comparing an image with a numeric gives `FALSE` for `NaN` pixels with every
  operator except `!=`, as comparing two images does. Before, `NaN < x` and
  `NaN > x` were both `TRUE` (#240).
* `AntsImageHeaderInfo()` no longer returns the direction matrix transposed,
  so it agrees with the direction of the image read from the file (#239,
  item 1 of #198).

# ANTsRCore 0.10.0

## Breaking changes

* ANTsRCore now builds ANTs `24e85d3b` (2026-11-19, ANTs main) instead of
  `516d241` (2025-05-09), and needs ITKR 0.7.0, which builds ITK `18d89fd6`,
  the ITK that this ANTs pins (#233). ITKR 0.7.0 moves ITK forward from
  `20edc269` (April 2025).
* `createJacobianDeterminantImage()` may give slightly different results for
  warps whose images have a non-identity direction matrix. ANTs `43d5bde`
  changed how `DeformationFieldGradientTensorImageFilter` handles the
  direction, and removed `SetOrder()` and `SetUseCenteredDifference()`. It
  always computes the order-2 centered difference, which ANTsRCore already
  asked for (#233).

## Bug fixes

* `%%` and `%/%` give the same answer on every pixel on Windows (#235). They
  computed in `long double`, whose precision on MinGW x86_64 is set per
  thread, so ITK's worker threads could disagree with the main thread: an
  image filled with `3` gave both `29` and `30` for `img %/% 0.1`. They now
  compute in `double` and keep the remainder exact, so tiny remainders are
  not lost.
* `%%` and `%/%` no longer return `NaN` or `Inf` for huge finite operands
  whose result fits in a double, such as `-1.7e308 %% 1e308` (#236).

## Build

* ANTs is built without its TRX tractography apps
  (`-DUSE_TractographyTRX=OFF`). Newer ANTs builds them by default, and they
  need an ITK module that ITKR doesn't build (#234).
* Windows: ANTsRCore links `powrprof`, which ITK `18d89fd6`'s KWSys needs
  (#237).

# ANTsRCore 0.9.0

## Breaking changes

* `/`, `%%` and `%/%` on an integer image (`unsigned int` or
  `unsigned char`) are now computed in double, as R does, and return a
  `float` image (a `double` image when the other operand is a `double`
  image). Before, they were computed in the integer type: `5 / 2` gave `2`,
  and a zero divisor raised SIGFPE and killed R. `lab / 0` now gives `Inf`
  and `0 / 0` gives `NaN` (#223).
* `%%` and `%/%` now follow R's algorithm for every pixel type, so float and
  double images change too: `-1 %% 5` is `4`, `3 %/% 0.1` is `29`,
  `3 %% Inf` is `3` (#223). Other operators (`+`, `-`, `*`, `^`) keep the
  integer pixel type (#193).
* Masks, neighborhoods, pixel indices, spacing and origin are bounds-checked
  (#224, fixes #186, #189, #190). Each of these used to read or write outside
  the image buffer and now raises an R error:
  * `antsImage_SetByImage` (`x[mask] <- value`) stops when the mask's size,
    dimension or pixel type does not match the image, or the image has
    several channels. A mismatched mask used to corrupt the heap and could
    segfault.
  * `antsImage_GetNeighborhoodMatrix` (`getNeighborhoodInMask`) accepts a
    mask of any pixel type and stops when its size or dimension differs from
    the image, and rejects a one-channel vector mask (which used to
    segfault). One mask rule (`> 0`) now applies in every mode.
  * `antsImage_GetNeighborhood` (`getNeighborhoodAtVoxel`) stops unless the
    kernel has an odd size in every dimension, and requires its centre to be
    inside the image.
  * Neighborhood radii must be finite, non-negative whole numbers, and a
    neighborhood can hold at most 2^31 - 1 pixels.
  * `antsImage_SetPixels` checks every index before writing. An
    out-of-bounds index returns flag 3 and leaves the image unchanged.
  * `antsImage_SetSpacing` and `antsImage_SetOrigin` stop unless they are
    given one value per dimension.

## Bug fixes

* `antsImage_GetPixels` and `antsImage_SetPixels` with an empty index select
  no voxels instead of reading or writing out of bounds (#224).
* Dividing a mixed integer and float vector image no longer gives wrong
  values (#223).
* `N3BiasFieldCorrection` prints the exception's message when it fails,
  instead of "Exception caught." (#221). `tools/patch_ants.R` applies this
  stopgap to the ANTs sources at configure time until `antstag` includes
  ANTsX/ANTs#2084.
* Windows: R no longer hangs on exit after ANTsRCore has run an ITK filter
  (#232). ITK is linked statically into `ANTsRCore.dll`, and its thread
  pool waited at exit for worker threads that Windows had already
  terminated; `R CMD check` stalled after the tests until it timed out.
  ANTsRCore now uses ITK's Platform threader on Windows, which starts and
  joins its threads within each filter call, so no pool threads outlive a
  call, also when the package is unloaded mid-session.
* Windows: the ANTs sources and the files CMake generates keep LF line
  endings, so `R CMD check` no longer reports CR/CRLF in sources, headers
  and Makefiles (#232).

# ANTsRCore 0.8.6

## Breaking changes

* A failed ANTs routine is now an R error instead of a silent return value of
  `1` (#229). This covers all 15 wrappers that call ANTs command-line
  routines: AntsAffineInitializer, AntsApplyTransforms,
  AntsApplyTransformsToPoints, AntsMotionCorr, AntsRegistration,
  antsJointFusion, Atropos, DenoiseImage, KellyKapowski,
  LabelClustersUniquely, LabelGeometryMeasures, N3BiasFieldCorrection,
  N4BiasFieldCorrection, sccanX and ThresholdImage. The error gives the exit
  code and the routine's last lines of output, or the exception message.
* Removed the unused exports `antsImageArith`, `antsImage_isna`,
  `antsImage_RelationalOperators`, `makeImageR`, `rcpp_hello_world22` and
  `rcpp_hello_world33` (#225).

## Bug fixes

* `AntsImageHeaderInfo()` raises an R error instead of crashing R when no
  ImageIO can read a file (#222, fixes #188), and reports an ITK exception
  while reading a header as `"cannot read image header: <description>"`
  (#230).
