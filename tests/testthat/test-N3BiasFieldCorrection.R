# tools/patch_ants.R makes N3BiasFieldCorrection print the ITK exception when
# Update() fails: with positional arguments it printed only "Exception
# caught.", and with flag arguments nothing unless verbose. Since #229 a
# failed routine is an R error carrying the last lines it printed, so the
# exception text is in the error message. Remove these tests' reliance on the
# patch once antstag includes ANTsX/ANTs#2084.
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

n3_error <- function(args) {
  quietly(tryCatch(N3BiasFieldCorrection(args), error = function(e) e))
}

test_that("a failed N3 (positional arguments) is an R error with the exception", {
  set.seed(1)
  img <- random_image(c(10, 10))
  out <- AntsImageClone(img, "float")
  # A shrink factor of 6 is too large for a 10 x 10 image.
  err <- n3_error(c("2", ptr_arg(img), ptr_arg(out), "6"))
  expect_s3_class(err, "error")
  msg <- conditionMessage(err)
  expect_match(msg, "N3BiasFieldCorrection failed")
  expect_match(msg, "N3BiasFieldCorrection: exception during Update\\(\\): .+")
  expect_no_match(msg, "Exception caught\\.")
})

test_that("a failed N3 (flag arguments, not verbose) is an R error with the exception", {
  set.seed(1)
  img <- random_image(c(10, 10))
  out <- AntsImageClone(img, "float")
  err <- n3_error(c("-d", "2", "-i", ptr_arg(img), "-s", "6", "-o", ptr_arg(out)))
  expect_s3_class(err, "error")
  msg <- conditionMessage(err)
  expect_match(msg, "N3BiasFieldCorrection failed")
  expect_match(msg, "N3BiasFieldCorrection: exception during Update\\(\\): .+")
})
