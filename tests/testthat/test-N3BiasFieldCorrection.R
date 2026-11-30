# ANTsR passes images to the command-line style functions as the text of
# their external pointer ("<pointer: 0x...>"), as .int_antsProcessArguments().
ptr_arg <- function(img) as.character(c(img@pointer))

random_image <- function(dims) {
  d <- length(dims)
  antsImage_asantsImage(
    array(stats::rnorm(prod(dims)), dim = dims), "float",
    rep(1, d), rep(0, d), diag(d), FALSE
  )
}

test_that("a failed N3 returns non-zero and prints the exception message", {
  set.seed(1)
  img <- random_image(c(10, 10))
  out <- AntsImageClone(img, "float")
  # A shrink factor of 6 is too large for a 10 x 10 image.
  args <- c("2", ptr_arg(img), ptr_arg(out), "6")
  res <- NULL
  printed <- capture.output(res <- N3BiasFieldCorrection(args))
  expect_false(identical(res, 0L))
  expect_true(any(grepl(
    "^N3BiasFieldCorrection: exception during Update\\(\\): .+", printed
  )))
  expect_false(any(grepl("^Exception caught\\.$", printed)))
})
