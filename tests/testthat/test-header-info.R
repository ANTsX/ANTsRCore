test_that("AntsImageHeaderInfo errors on a file ITK cannot read (#188)", {
  # these used to dereference a null ImageIO and crash R
  for (ext in c(".txt", ".nrrd", ".mha", ".nii.gz")) {
    f <- tempfile(fileext = ext)
    writeLines("not an image", f)
    expect_error(AntsImageHeaderInfo(f), "cannot read image header")
    unlink(f)
  }
})

test_that("AntsImageHeaderInfo still reads a valid image", {
  img <- make_test_image(c(4, 5), 1, "float")
  f <- tempfile(fileext = ".nii.gz")
  AntsImageWrite(img, f, FALSE)
  info <- AntsImageHeaderInfo(f)
  expect_equal(info$dimensions, c(4, 5))
  expect_equal(info$nComponents, 1)
  unlink(f)
})

test_that("AntsImageHeaderInfo errors on a corrupt header ITK recognizes", {
  # NrrdImageIO accepts the file but ReadImageInformation() throws
  f <- tempfile(fileext = ".nrrd")
  writeLines(c("NRRD0004", "type: garbage", "dimension: zz", "sizes: x y"), f)
  expect_error(AntsImageHeaderInfo(f), "cannot read image header: .*Error reading")
  unlink(f)
})
