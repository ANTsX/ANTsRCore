# `+`, `-`, `*` and `^` on integer images are computed in double and
# returned as float, like `/`, `%%` and `%/%` (#193). In the integer type,
# the numeric was truncated first (img * 0.5 == 0) and results wrapped around
# (0 - 1 == 255).

int_types <- c("unsigned int", "unsigned char")

test_that("+, -, * and ^ on integer images match R (#193)", {
  for (pt in int_types) {
    img <- make_test_image(c(4, 4), 3, pt)
    for (op in c("+", "-", "*", "^")) {
      # 3^300 overflows float, so 300 (which wraps an unsigned char) is
      # left out of ^
      xs <- if (op == "^") c(0.5, 2, -1, -4.5, 30) else c(0.5, 2, -1, -4.5, 300)
      for (x in xs) {
        info <- paste(pt, op, x)
        res <- antsImageArithImageNumeric(img, x, op)
        expect_identical(res@pixeltype, "float", info = info)
        expect_equal(img_values(res), do.call(op, list(3, x)),
                     tolerance = 1e-6, info = info)
        res <- antsImageArithNumericImage(x, img, op)
        expect_identical(res@pixeltype, "float", info = info)
        expect_equal(img_values(res), do.call(op, list(x, 3)),
                     tolerance = 1e-6, info = info)
      }
    }
  }
})

test_that("image-image arithmetic on integer images does not wrap (#193)", {
  for (pt in int_types) {
    two <- make_test_image(c(4, 4), 2, pt)
    three <- make_test_image(c(4, 4), 3, pt)
    expect_equal(img_values(antsImageArithImageImage(two, three, "-")), -1)
    res <- antsImageArithImageImage(two, three, "+")
    expect_identical(res@pixeltype, "float")
    expect_equal(img_values(res), 5)
  }
  big <- make_test_image(c(4, 4), 200, "unsigned char")
  expect_equal(img_values(antsImageArithImageImage(big, big, "+")), 400)
  expect_equal(img_values(antsImageArithImageImage(big, big, "*")), 40000)
})

test_that("integer and double images still give a double result", {
  lab <- make_test_image(c(4, 4), 3, "unsigned char")
  dbl <- make_test_image(c(4, 4), 0.25, "double")
  res <- antsImageArithImageImage(lab, dbl, "-")
  expect_identical(res@pixeltype, "double")
  expect_equal(img_values(res), 2.75)
})
