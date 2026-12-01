# ANTsR passes images to the command-line style routines as the text of
# their external pointer ("<pointer: 0x...>"), as .int_antsProcessArguments().
ptr_arg <- function(img) as.character(c(img@pointer))

random_image <- function(dims) {
  d <- length(dims)
  antsImage_asantsImage(
    array(stats::rnorm(prod(dims)), dim = dims), "float",
    rep(1, d), rep(0, d), diag(d), FALSE
  )
}

# The routines print as they run; keep that out of the test output.
quietly <- function(expr) {
  utils::capture.output(res <- expr, type = "output")
  res
}

test_that("a routine that returns EXIT_FAILURE is an R error with its output", {
  printed <- utils::capture.output(
    expect_error(
      ThresholdImage(c("5", "in.nii.gz", "out.nii.gz", "1", "2")),
      "ThresholdImage failed \\(exit code 1\\):\nUnsupported dimension"
    )
  )
  # the output still reaches the console as it is written
  expect_true(any(grepl("Unsupported dimension", printed)))
})

test_that("a routine that throws is an R error with the exception message", {
  quietly(expect_error(
    ThresholdImage(c("x", "in.nii.gz", "out.nii.gz", "1", "2")),
    "ThresholdImage failed: .*stoi"
  ))
})

test_that("a failed N3 is an R error, not a silent 1 (replaces #221)", {
  set.seed(1)
  img <- random_image(c(10, 10))
  out <- AntsImageClone(img, "float")
  # A shrink factor of 6 is too large for a 10 x 10 image.
  quietly(expect_error(
    N3BiasFieldCorrection(c("2", ptr_arg(img), ptr_arg(out), "6")),
    "N3BiasFieldCorrection failed"
  ))
})

test_that("unbalanced brackets in the arguments are an error", {
  expect_error(
    N4BiasFieldCorrection(c("-d", "2", "-i", "[", "x")),
    "N4BiasFieldCorrection: unbalanced \\[ \\] in the arguments"
  )
})

test_that("usage and help calls still return normally", {
  # no arguments prints the usage and returns EXIT_FAILURE, as ANTs does
  printed <- utils::capture.output(res <- ThresholdImage(character(0)))
  expect_identical(res, 1L)
  expect_true(any(grepl("Usage", printed)))
  printed <- utils::capture.output(res <- ThresholdImage("--help"))
  expect_identical(res, 0L)
  expect_true(any(grepl("Usage", printed)))
})

test_that("console output works normally after a failure", {
  quietly(try(ThresholdImage(c("5", "a", "b", "1", "2")), silent = TRUE))
  printed <- utils::capture.output(ThresholdImage("--help"))
  expect_true(any(grepl("Usage", printed)))
})

test_that("a successful routine returns 0", {
  img <- random_image(c(10, 10))
  out <- AntsImageClone(img, "float")
  res <- quietly(ThresholdImage(c("2", ptr_arg(img), ptr_arg(out), "0", "1")))
  expect_identical(res, 0L)
})
