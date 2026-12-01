# Patches to the ANTs source cloned by configure / configure.win.
# Run from the ANTs source directory: Rscript ../../tools/patch_ants.R
# Each patch replaces an exact block of text. A block that is missing (ANTs
# changed upstream) is reported and skipped, so the build still goes ahead.

patch_file <- function(file, old, new) {
  if (!file.exists(file)) {
    message("patch_ants.R: ", file, " not found; skipping")
    return(invisible(FALSE))
  }
  x <- paste(readLines(file, warn = FALSE), collapse = "\n")
  old <- paste(old, collapse = "\n")
  if (!grepl(old, x, fixed = TRUE)) {
    message("patch_ants.R: expected text not found in ", file, "; skipping")
    return(invisible(FALSE))
  }
  x <- sub(old, paste(new, collapse = "\n"), x, fixed = TRUE)
  # Binary connection: keep LF line endings on Windows too.
  con <- file(file, "wb")
  on.exit(close(con))
  writeLines(x, con)
  message("patch_ants.R: patched ", file)
  invisible(TRUE)
}

# N3BiasFieldCorrection: a failed Update() printed only "Exception caught."
# (positional arguments) or nothing unless verbose (flag arguments). Print
# the exception message. std::cout/std::cerr reach the R console through
# antsr_redirect.h.
# Upstream fix: https://github.com/ANTsX/ANTs/pull/2084. Remove this patch
# (and this script, if it is the last one) once antstag includes it.
n3 <- "Examples/N3BiasFieldCorrection.cxx"
patch_file(n3,
  old = c(
    "  catch (...)",
    "  {",
    "    std::cout << \"Exception caught.\" << std::endl;",
    "    return EXIT_FAILURE;",
    "  }"
  ),
  new = c(
    "  catch (const itk::ExceptionObject & e)",
    "  {",
    "    std::cout << \"N3BiasFieldCorrection: exception during Update(): \" << e.GetDescription() << std::endl;",
    "    return EXIT_FAILURE;",
    "  }",
    "  catch (const std::exception & e)",
    "  {",
    "    std::cout << \"N3BiasFieldCorrection: exception during Update(): \" << e.what() << std::endl;",
    "    return EXIT_FAILURE;",
    "  }",
    "  catch (...)",
    "  {",
    "    std::cout << \"N3BiasFieldCorrection: unknown exception during Update()\" << std::endl;",
    "    return EXIT_FAILURE;",
    "  }"
  )
)
patch_file(n3,
  old = c(
    "  catch (const itk::ExceptionObject & e)",
    "  {",
    "    if (verbose)",
    "    {",
    "      std::cerr << \"Exception caught: \" << e << std::endl;",
    "    }",
    "    return EXIT_FAILURE;",
    "  }"
  ),
  new = c(
    "  catch (const itk::ExceptionObject & e)",
    "  {",
    "    std::cerr << \"N3BiasFieldCorrection: exception during Update(): \" << e.GetDescription() << std::endl;",
    "    return EXIT_FAILURE;",
    "  }",
    "  catch (const std::exception & e)",
    "  {",
    "    std::cerr << \"N3BiasFieldCorrection: exception during Update(): \" << e.what() << std::endl;",
    "    return EXIT_FAILURE;",
    "  }"
  )
)
