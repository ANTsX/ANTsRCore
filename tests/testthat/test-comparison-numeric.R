ops <- c("==", "!=", "<=", ">=", "<", ">")

compare <- function(img, x, op) {
  img_values(antsImageComparisonImageNumeric(img, x, op))
}

test_that("integer images compare with the numeric as R does (#195)", {
  for (pt in c("unsigned char", "unsigned int")) {
    img <- make_test_image(c(4, 4), 2, pt)
    for (x in c(2, 2.5, 1.5, -1, 300, 1e10)) {
      for (op in ops) {
        expect_equal(
          compare(img, x, op), as.numeric(do.call(op, list(2, x))),
          info = paste(pt, op, x)
        )
      }
    }
  }
})

test_that("float images still equal the numeric they were filled with", {
  img <- make_test_image(c(4, 4), 0.1, "float")
  expect_equal(compare(img, 0.1, "=="), 1)
  expect_equal(compare(img, 0.1, "!="), 0)
  expect_equal(compare(img, 0.1, "<="), 1)
  expect_equal(compare(img, 0.1, ">="), 1)
  expect_equal(compare(img, 0.1, "<"), 0)
  expect_equal(compare(img, 0.1, ">"), 0)
})

test_that("NaN pixels are FALSE for every comparison except !=", {
  for (pt in c("float", "double")) {
    img <- make_test_image(c(4, 4), NaN, pt)
    for (op in ops) {
      expect_equal(compare(img, 1, op), as.numeric(op == "!="), info = paste(pt, op))
    }
  }
})
