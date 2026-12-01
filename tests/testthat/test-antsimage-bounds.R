# Inputs that don't match the image used to read or write outside the image
# buffer (#186, #189, #190); they now raise an error.

seq_image <- function(dims) {
  d <- length(dims)
  antsImage_asantsImage(
    array(seq_len(prod(dims)), dim = dims), "float",
    rep(1, d), rep(0, d), diag(d), FALSE
  )
}

all_values <- function(x) {
  region <- methods::new("antsRegion", index = integer(), size = integer())
  as.vector(antsImage_asVector(x, logical(), region))
}

# --- x[mask] <- value (#186) -------------------------------------------------

test_that("SetByImage rejects a mask of a different size (#186)", {
  small <- make_test_image(c(4, 4), 1)
  bigmask <- make_test_image(c(300, 300), 1, "unsigned char")
  expect_error(antsImage_SetByImage(small, bigmask, 0), "same size")
  expect_identical(img_values(small), 1)
})

test_that("SetByImage rejects a mask of a different dimension or pixeltype (#186)", {
  img <- make_test_image(c(4, 4, 4), 1)
  expect_error(
    antsImage_SetByImage(img, make_test_image(c(4, 4), 1, "unsigned char"), 0),
    "dimensions"
  )
  expect_error(
    antsImage_SetByImage(img, make_test_image(c(4, 4, 4), 1), 0),
    "unsigned char"
  )
})

test_that("SetByImage rejects a value of the wrong length (#186)", {
  img <- make_test_image(c(4, 4), 1)
  mask <- make_test_image(c(4, 4), 1, "unsigned char")
  expect_error(antsImage_SetByImage(img, mask, c(1, 2)), "Length of 'value'")
})

test_that("SetByImage still assigns through a matching mask", {
  img <- make_test_image(c(4, 4), 1)
  mask <- make_test_image(c(4, 4), 1, "unsigned char")
  res <- antsImage_SetByImage(img, mask, 7)
  expect_identical(img_values(res), 7)
  res <- antsImage_SetByImage(img, mask, as.numeric(1:16))
  expect_equal(all_values(res), 1:16)
})

# --- getNeighborhoodInMask / getNeighborhoodAtVoxel (#189) --------------------

test_that("GetNeighborhoodMatrix rejects a mask of a different size (#189)", {
  img <- make_test_image(c(10, 10), 1)
  mask <- make_test_image(c(100, 100), 1)
  expect_error(
    antsImage_GetNeighborhoodMatrix(img, mask, c(1, 1), 0, 0, 0, 0),
    "same size"
  )
  mask3 <- make_test_image(c(10, 10, 10), 1)
  expect_error(
    antsImage_GetNeighborhoodMatrix(img, mask3, c(1, 1), 0, 0, 0, 0),
    "dimensions"
  )
})

test_that("GetNeighborhoodMatrix accepts a mask of any pixeltype (#189)", {
  img <- seq_image(c(5, 5))
  for (pt in c("float", "double", "unsigned int", "unsigned char")) {
    mask <- make_test_image(c(5, 5), 1, pt)
    m <- antsImage_GetNeighborhoodMatrix(img, mask, c(1, 1), 0, 0, 0, 0)
    expect_identical(dim(m), c(9L, 25L))
    # centre pixel of each neighborhood is the image value at that voxel
    expect_equal(m[5, ], 1:25)
  }
})

test_that("GetNeighborhoodMatrix keeps fractional mask values for every image pixeltype (#189)", {
  # The mask used to be cast to the image's pixeltype, so a 0.5 mask selected
  # every voxel of a float image and none of an integer image.
  mask <- make_test_image(c(2, 2), 0.5, "float")
  for (pt in c("float", "double", "unsigned int", "unsigned char")) {
    img <- make_test_image(c(2, 2), 3, pt)
    m <- antsImage_GetNeighborhoodMatrix(img, mask, c(0, 0), 0, 0, 0, 0)
    expect_identical(ncol(m), 4L, info = pt)
    expect_equal(as.vector(m), rep(3, 4), info = pt)
  }
})

test_that("GetNeighborhoodMatrix uses mask > 0 in every mode (#189)", {
  # Voxels were counted with > 0 but the default and gradient paths filled
  # columns only for > 1e-6, so a 1e-8 mask gave all-zero columns there and
  # real values with spatial output.
  img <- seq_image(c(2, 2))
  mask <- make_test_image(c(2, 2), 1e-8, "float")
  default <- antsImage_GetNeighborhoodMatrix(img, mask, c(0, 0), 0, 0, 0, 0)
  spatial <- antsImage_GetNeighborhoodMatrix(img, mask, c(0, 0), 0, 0, 1, 0)
  gradient <- antsImage_GetNeighborhoodMatrix(img, mask, c(0, 0), 0, 0, 0, 1)
  expect_equal(as.vector(default), 1:4)
  expect_equal(as.vector(spatial$values), 1:4)
  expect_equal(as.vector(gradient$values), 1:4)
})

test_that("neighborhood radii must be finite, whole and not too large (#189)", {
  img <- seq_image(c(5, 5))
  mask <- make_test_image(c(5, 5), 1)
  for (r in list(c(-1, 1), c(1.5, 1), c(Inf, 1), c(NA, 1), c(NaN, 1))) {
    expect_error(antsImage_GetNeighborhoodMatrix(img, mask, r, 0, 0, 0, 0), "radius",
                 info = deparse(r))
  }
  expect_error(antsImage_GetNeighborhoodMatrix(img, mask, c(1e6, 1e6), 0, 0, 0, 0),
               "too large")
  # Inf passed the old odd-size check, since Inf == floor(Inf)
  expect_error(antsImage_GetNeighborhood(img, c(3, 3), 1, c(Inf, 1), 0), "radius")
  expect_error(antsImage_GetNeighborhood(img, c(3, 3), 1, c(1e6, 1e6), 0), "too large")
  # valid radii still work
  expect_identical(dim(antsImage_GetNeighborhoodMatrix(img, mask, c(1, 0), 0, 0, 0, 0)),
                   c(3L, 25L))
})

test_that("GetNeighborhood rejects even or mis-sized kernels (#189)", {
  img <- make_test_image(c(20, 20), 1)
  expect_error(
    antsImage_GetNeighborhood(img, c(10, 10), rep(1, 16), c(1.5, 1.5), 0),
    "odd size"
  )
  expect_error(
    antsImage_GetNeighborhood(img, c(10, 10), rep(1, 16), c(1, 1), 0),
    "prod\\(2 \\* radius \\+ 1\\)"
  )
})

test_that("GetNeighborhood returns the kernel's neighborhood (#189)", {
  img <- seq_image(c(5, 5))
  res <- antsImage_GetNeighborhood(img, c(3, 3), rep(1, 9), c(1, 1), 0)
  expect_equal(res$values, c(7, 8, 9, 12, 13, 14, 17, 18, 19))
})

test_that("GetNeighborhoodMatrix rejects a one-channel vector mask (#189)", {
  # mergeChannels() of one image is an itk::VectorImage with components == 1;
  # it passed the components check and was cast to a scalar itk::Image.
  img <- seq_image(c(5, 5))
  vmask <- mergeChannelsR(list(make_test_image(c(5, 5), 1)))
  expect_true(vmask@isVector)
  expect_equal(vmask@components, 1)
  expect_error(
    antsImage_GetNeighborhoodMatrix(img, vmask, c(1, 1), 0, 0, 0, 0),
    "single-channel"
  )
})

test_that("GetNeighborhood rejects a non-finite or outside center (#189)", {
  img <- seq_image(c(5, 5))
  for (bad in list(c(NaN, 3), c(NA, 3), c(Inf, 3), c(-Inf, 3), c(1e300, 3),
                   c(3, -1e300), c(0, 3), c(6, 3), c(3, 0.5))) {
    expect_error(antsImage_GetNeighborhood(img, bad, rep(1, 9), c(1, 1), 0),
                 "not inside", info = deparse(bad))
  }
  # a center on the edge still works; offsets outside the image are NA
  res <- antsImage_GetNeighborhood(img, c(1, 1), rep(1, 9), c(1, 1), 0)
  expect_equal(res$values, c(NA, NA, NA, NA, 1, 2, NA, 6, 7))
})

# --- antsSetPixels / antsGetPixels (#190) ------------------------------------

test_that("SetPixels does not write outside the image (#190)", {
  img <- make_test_image(c(10, 10), 0)
  res <- antsImage_SetPixels(img, list(c(1, 1000), 1), c(1, 2))
  expect_identical(res$flag, 3L)
  # nothing is written, not even the in-bounds index
  expect_identical(img_values(img), 0)

  res <- antsImage_SetPixels(img, list(c(0), 1), 5)
  expect_identical(res$flag, 3L)
  expect_identical(img_values(img), 0)

  # fractional, NA and infinite indices are rejected before writing, and a
  # fraction below 1 is not truncated onto the first voxel
  for (bad in list(0.5, NA_real_, Inf, -Inf, 11.2, 1e300)) {
    res <- antsImage_SetPixels(img, list(c(1, bad), 1), 5)
    expect_identical(res$flag, 3L)
    expect_identical(img_values(img), 0)
  }
})

test_that("SetPixels with an empty index writes nothing (#190)", {
  # As in R (x[NULL, 1] <- v), an empty index selects no voxels. It used to
  # be filled 0-based and then shifted to -1.
  img <- make_test_image(c(3, 4), 0)
  res <- antsImage_SetPixels(img, list(integer(0), 2), 1)
  expect_identical(res$flag, 0L)
  expect_identical(img_values(img), 0)
})

test_that("SetPixels writes a row and a column (#190)", {
  img <- make_test_image(c(3, 4), 0)
  res <- antsImage_SetPixels(img, list(2, 1:4), as.numeric(1:4))
  expect_identical(res$flag, 0L)
  res <- antsImage_SetPixels(img, list(1:3, 1), 9)
  arr <- array(all_values(img), c(3, 4))
  expect_equal(arr[2, 2:4], 2:4)
  expect_equal(arr[, 1], c(9, 9, 9))
})

test_that("GetPixels with an empty index returns nothing (#190)", {
  img <- seq_image(c(3, 4))
  expected <- array(1:12, c(3, 4))
  # used to write into a reserve()d, zero-length vector
  expect_length(antsImage_GetPixels(img, list(integer(0), 2)), 0)
  expect_length(antsImage_GetPixels(img, list(3, integer(0))), 0)
  expect_equal(as.vector(antsImage_GetPixels(img, list(1:3, 2))), expected[, 2])
  expect_equal(as.vector(antsImage_GetPixels(img, list(3, 1:4))), expected[3, ])
  expect_error(antsImage_GetPixels(img, list(4, 1)), "not inside")
  expect_error(antsImage_GetPixels(img, list(0, 1)), "not inside")
  expect_error(antsImage_GetPixels(img, list(0.5, 1)), "not inside")
  expect_error(antsImage_GetPixels(img, list(NA_real_, 1)), "not inside")
  # R-style truncation of fractional indices inside the image still works
  expect_equal(as.vector(antsImage_GetPixels(img, list(2.7, 1))), expected[2, 1])
})

# --- antsSetSpacing / antsSetOrigin (#190) -----------------------------------

test_that("SetSpacing and SetOrigin check the vector length (#190)", {
  img <- make_test_image(c(4, 4, 4), 1)
  expect_error(antsImage_SetSpacing(img, c(2, 2)), "one value per image dimension")
  expect_error(antsImage_SetOrigin(img, 1), "one value per image dimension")
  antsImage_SetSpacing(img, c(2, 3, 4))
  expect_equal(antsImage_GetSpacing(img), c(2, 3, 4))
  antsImage_SetOrigin(img, c(1, 2, 3))
  expect_equal(antsImage_GetOrigin(img), c(1, 2, 3))
})
