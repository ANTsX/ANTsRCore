test_that("& and | treat every non-zero value as TRUE (#194)", {
  for (pt in c("unsigned char", "unsigned int")) {
    for (av in c(0, 1, 2, 255)) {
      a <- make_test_image(c(4, 4), av, pt)
      for (bv in c(0, 1, 2, 4)) {
        b <- make_test_image(c(4, 4), bv, pt)
        info <- paste(pt, av, bv)
        expect_equal(img_values(antsImageLogicImageImage(a, b, "&")),
                     as.numeric(av & bv), info = info)
        expect_equal(img_values(antsImageLogicImageImage(a, b, "|")),
                     as.numeric(av | bv), info = info)
      }
      for (x in list(TRUE, FALSE, 0.5, 256, 2L)) {
        info <- paste(pt, av, x)
        expect_equal(img_values(antsImageLogicImageNumeric(a, x, "&")),
                     as.numeric(av & x), info = info)
        expect_equal(img_values(antsImageLogicImageNumeric(a, x, "|")),
                     as.numeric(av | x), info = info)
      }
    }
  }
})
