# `/`, `%%` and `%/%` on integer images are computed in float, as R promotes
# integers to double (#185). In the integer type they truncated and a zero
# divisor raised SIGFPE, killing R.

int_types <- c("unsigned int", "unsigned char")

test_that("dividing an integer image by zero gives Inf/NaN instead of SIGFPE (#185)", {
  for (pt in int_types) {
    lab <- make_test_image(c(4, 4), 3, pt)
    res <- antsImageArithImageNumeric(lab, 0, "/")
    expect_identical(res@pixeltype, "float")
    expect_identical(img_values(res), Inf)

    zero <- make_test_image(c(4, 4), 0, pt)
    expect_identical(img_values(antsImageArithNumericImage(1, zero, "/")), Inf)
    expect_true(is.nan(img_values(antsImageArithImageImage(zero, zero, "/"))))
    expect_identical(img_values(antsImageArithImageImage(lab, zero, "/")), Inf)
  }
})

test_that("integer image division is not truncated (#185)", {
  for (pt in int_types) {
    five <- make_test_image(c(4, 4), 5, pt)
    two <- make_test_image(c(4, 4), 2, pt)
    expect_equal(img_values(antsImageArithImageNumeric(five, 2, "/")), 2.5)
    expect_equal(img_values(antsImageArithNumericImage(1, two, "/")), 0.5)
    expect_equal(img_values(antsImageArithImageImage(five, two, "/")), 2.5)
  }
})

test_that("%% and %/% on integer images follow R semantics (#185)", {
  for (pt in int_types) {
    five <- make_test_image(c(4, 4), 5, pt)
    zero <- make_test_image(c(4, 4), 0, pt)

    expect_equal(img_values(antsImageArithImageNumeric(five, 3, "%%")), 5 %% 3)
    expect_equal(img_values(antsImageArithImageNumeric(five, 3, "%/%")), 5 %/% 3)
    expect_equal(img_values(antsImageArithNumericImage(-1, five, "%%")), -1 %% 5)
    expect_equal(img_values(antsImageArithNumericImage(-1, five, "%/%")), -1 %/% 5)

    expect_true(is.nan(img_values(antsImageArithImageNumeric(five, 0, "%%"))))
    expect_identical(img_values(antsImageArithImageNumeric(five, 0, "%/%")), 5 %/% 0)
    expect_true(is.nan(img_values(antsImageArithImageImage(five, zero, "%%"))))
    expect_identical(img_values(antsImageArithImageImage(five, zero, "%/%")), Inf)
  }
})

test_that("other operators keep the integer pixeltype", {
  lab <- make_test_image(c(4, 4), 3, "unsigned int")
  expect_identical(antsImageArithImageNumeric(lab, 2, "*")@pixeltype, "unsigned int")
  expect_identical(antsImageArithImageNumeric(lab, 2, "+")@pixeltype, "unsigned int")
})

test_that("float images are unchanged by the promotion", {
  img <- make_test_image(c(4, 4), 5)
  res <- antsImageArithImageNumeric(img, 2, "/")
  expect_identical(res@pixeltype, "float")
  expect_equal(img_values(res), 2.5)
})
