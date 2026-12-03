# `/`, `%%` and `%/%` on integer images are computed in double, as R promotes
# integers to double, and returned as float (#185). In the integer type they truncated and a zero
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

test_that("fractional numeric operands stay in double (#185)", {
  # The divisor used to be rounded to float, so 3 %/% 0.3 gave 9 and
  # 3 %% 0.3 gave about 0.3.
  for (pt in int_types) {
    three <- make_test_image(c(4, 4), 3, pt)
    for (y in c(0.1, 0.3, 0.7, 1.1, 2.5)) {
      expect_equal(img_values(antsImageArithImageNumeric(three, y, "%/%")), 3 %/% y,
                   info = paste(pt, y))
      # the result is float, so compare at float precision
      expect_equal(img_values(antsImageArithImageNumeric(three, y, "%%")), 3 %% y,
                   tolerance = 1e-6, info = paste(pt, y))
      expect_equal(img_values(antsImageArithImageNumeric(three, y, "/")), 3 / y,
                   tolerance = 1e-6, info = paste(pt, y))
    }
    expect_equal(img_values(antsImageArithNumericImage(0.9, three, "%/%")), 0.9 %/% 3)
    expect_equal(img_values(antsImageArithNumericImage(0.9, three, "%%")), 0.9 %% 3,
                 tolerance = 1e-6)
    expect_identical(antsImageArithImageNumeric(three, 0.3, "%%")@pixeltype, "float")
  }
})

test_that("%% and %/% match R's algorithm, not floor(x / y) (#185)", {
  # floor(3 / 0.1) is 30, but 0.1 is slightly more than 1/10, so R gives 29
  # and a remainder of about 0.1; and 3 - Inf * floor(3 / Inf) is NaN.
  for (pt in c(int_types, "float", "double")) {
    three <- make_test_image(c(4, 4), 3, pt)
    expect_identical(img_values(antsImageArithImageNumeric(three, 0.1, "%/%")), 29, info = pt)
    expect_equal(img_values(antsImageArithImageNumeric(three, 0.1, "%%")), 3 %% 0.1,
                 tolerance = 1e-6, info = pt)
    expect_identical(img_values(antsImageArithImageNumeric(three, Inf, "%%")), 3, info = pt)
    expect_identical(img_values(antsImageArithImageNumeric(three, -Inf, "%%")), -Inf, info = pt)
    expect_identical(img_values(antsImageArithImageNumeric(three, Inf, "%/%")), 0, info = pt)
    expect_identical(img_values(antsImageArithNumericImage(-1, three, "%%")), 2, info = pt)
    expect_identical(img_values(antsImageArithNumericImage(-1, three, "%/%")), -1, info = pt)
  }
})

test_that("%% keeps a tiny remainder of opposite sign to the divisor (#185)", {
  # The exact residual 1 - 2^-54 rounds to 1 as a double; correcting from
  # that rounded value would take off a whole period and give 0. R with
  # 80-bit long double gives 1 and -1.
  tiny <- 2^-54
  for (pt in c(int_types, "float", "double")) {
    one <- make_test_image(c(4, 4), 1, pt)
    expect_identical(img_values(antsImageArithNumericImage(-tiny, one, "%%")), 1, info = pt)
    expect_identical(img_values(antsImageArithNumericImage(-tiny, one, "%/%")), -1, info = pt)
  }
  for (pt in c("float", "double")) {
    neg <- make_test_image(c(4, 4), -tiny, pt)
    pos <- make_test_image(c(4, 4), tiny, pt)
    expect_identical(img_values(antsImageArithImageNumeric(neg, 1, "%%")), 1, info = pt)
    expect_identical(img_values(antsImageArithImageNumeric(neg, 1, "%/%")), -1, info = pt)
    expect_identical(img_values(antsImageArithImageNumeric(pos, -1, "%%")), -1, info = pt)
    expect_identical(img_values(antsImageArithImageNumeric(pos, -1, "%/%")), -1, info = pt)
    minus_one <- make_test_image(c(4, 4), -1, pt)
    expect_identical(img_values(antsImageArithNumericImage(tiny, minus_one, "%%")), -1, info = pt)
    expect_identical(img_values(antsImageArithImageImage(neg, make_test_image(c(4, 4), 1, pt), "%%")),
                     1, info = pt)
  }
})

test_that("%% and %/% on huge finite doubles do not overflow (#185)", {
  # floor(x / y) * y overflows double for these, although both results are
  # representable: R gives 3e307 and -2, not NaN and Inf.
  # make_test_image builds via float, which cannot hold 1.7e308
  double_image <- function(value) {
    antsImage_asantsImage(array(value, c(4, 4)), "double", c(1, 1), c(0, 0), diag(2), FALSE)
  }
  cases <- list(c(-1.7e308, 1e308), c(1.7e308, -1e308), c(-1.7e308, -1e308), c(1.7e308, 1e308))
  for (xy in cases) {
    x <- xy[1]
    y <- xy[2]
    info <- paste(x, y)
    xi <- double_image(x)
    yi <- double_image(y)
    for (res in list(antsImageArithImageNumeric(xi, y, "%%"),
                     antsImageArithNumericImage(x, yi, "%%"),
                     antsImageArithImageImage(xi, yi, "%%"))) {
      expect_identical(res@pixeltype, "double", info = info)
      expect_identical(img_values(res), x %% y, info = info)
    }
    for (res in list(antsImageArithImageNumeric(xi, y, "%/%"),
                     antsImageArithNumericImage(x, yi, "%/%"),
                     antsImageArithImageImage(xi, yi, "%/%"))) {
      expect_identical(img_values(res), x %/% y, info = info)
    }
  }
})

test_that("unsigned int values above 2^24 are not rounded (#185)", {
  big <- 2^24 + 1
  # make_test_image builds via float, which cannot hold 2^24 + 1
  arr <- array(big, c(4, 4))
  u <- AntsImageClone(
    antsImage_asantsImage(arr, "double", c(1, 1), c(0, 0), diag(2), FALSE),
    "unsigned int"
  )
  expect_equal(img_values(u), big)
  d <- make_test_image(c(4, 4), 2, "double")

  res <- antsImageArithImageImage(u, d, "%%")
  expect_identical(res@pixeltype, "double")
  expect_identical(img_values(res), big %% 2)
  expect_identical(img_values(antsImageArithImageImage(u, d, "%/%")), big %/% 2)
  expect_identical(img_values(antsImageArithImageImage(d, u, "/")), 2 / big)
  # computed in double before the float result, so the remainder is exact
  res <- antsImageArithImageNumeric(u, 2, "%%")
  expect_identical(res@pixeltype, "float")
  expect_identical(img_values(res), big %% 2)
  expect_identical(img_values(antsImageArithNumericImage(big + 1, u, "%%")), 1)
  expect_identical(img_values(antsImageArithImageImage(u, u, "%%")), 0)
  expect_identical(antsImageArithImageImage(u, u, "%%")@pixeltype, "float")
})

test_that("mixed integer and float vector images support division in both orders", {
  vector_image <- function(values, pixeltype) {
    mergeChannelsR(lapply(values, function(value) {
      make_test_image(c(4, 4), value, pixeltype)
    }))
  }

  integers <- c(5, 7)
  fractions <- c(2.5, 2)
  floating <- vector_image(fractions, "float")
  for (pt in int_types) {
    integer_image <- vector_image(integers, pt)
    for (op in c("/", "%%", "%/%")) {
      operate <- match.fun(op)
      left <- antsImageArithImageImage(integer_image, floating, op)
      right <- antsImageArithImageImage(floating, integer_image, op)

      expect_identical(left@pixeltype, "float")
      expect_identical(right@pixeltype, "float")
      expect_equal(vapply(splitChannelsR(left), img_values, numeric(1)),
                   operate(integers, fractions), tolerance = 1e-6)
      expect_equal(vapply(splitChannelsR(right), img_values, numeric(1)),
                   operate(fractions, integers), tolerance = 1e-6)
    }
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
