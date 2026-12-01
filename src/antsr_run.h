// Runs an ANTs command-line routine (ants::Name(args, out_stream)) for R.
//
// The routines report a failure by printing a message and returning
// non-zero (EXIT_FAILURE); some throw instead. Either way R used to get back
// a 1, which the ANTsR wrappers ignore, so a failed call silently returned
// its (unchanged) output image. antsr_run() turns a failure into an R error
// that carries what the routine printed.
//
// Output still reaches the R console as it is written (see
// antsr_redirect.h); while the routine runs it is also kept, so the error
// can repeat the last lines. A call with no arguments only prints the usage
// (and returns EXIT_FAILURE), so that is not an error.
#ifndef ANTSR_RUN_H
#define ANTSR_RUN_H

#include <Rcpp.h>

#include <sstream>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

#include "antsr_redirect.h"

namespace antsr_run_detail
{
inline std::string *    captured = nullptr;
inline std::thread::id  capture_thread;
inline void          (*forward_write)(const char *, int, bool) = nullptr;

// Installed as antsr_console_write while a routine runs: writes to the console
// as before and keeps a copy of what R's main thread wrote.
inline void
capturing_write(const char * s, int n, bool err)
{
  if (forward_write)
    forward_write(s, n, err);
  if (captured && n > 0 && std::this_thread::get_id() == capture_thread)
    captured->append(s, static_cast<std::string::size_type>(n));
}

// The out_stream given to the routine: like Rcpp::Rcout, but through
// antsr_console_write so it is captured too.
class console_buf : public std::streambuf
{
protected:
  int_type
  overflow(int_type c) override
  {
    if (c != traits_type::eof())
    {
      char ch = traits_type::to_char_type(c);
      xsputn(&ch, 1);
    }
    return traits_type::not_eof(c);
  }

  std::streamsize
  xsputn(const char * s, std::streamsize n) override
  {
    if (n > 0 && antsr_console_write)
      antsr_console_write(s, static_cast<int>(n), false);
    return n;
  }
};

// Captures console output for its lifetime and restores the previous writer
// afterwards, also when the routine throws.
class capture_scope
{
public:
  explicit capture_scope(std::string & buffer)
    : m_write(antsr_console_write)
    , m_captured(captured)
    , m_forward(forward_write)
    , m_thread(capture_thread)
  {
    if (m_write != &capturing_write)
      forward_write = m_write;
    captured = &buffer;
    capture_thread = std::this_thread::get_id();
    antsr_console_write = &capturing_write;
  }

  ~capture_scope()
  {
    antsr_console_write = m_write;
    captured = m_captured;
    forward_write = m_forward;
    capture_thread = m_thread;
  }

  capture_scope(const capture_scope &) = delete;
  capture_scope & operator=(const capture_scope &) = delete;

private:
  void (*m_write)(const char *, int, bool);
  std::string *   m_captured;
  void (*m_forward)(const char *, int, bool);
  std::thread::id m_thread;
};

// The last few non-empty lines of the output, for the error message.
inline std::string
last_lines(const std::string & output, std::size_t max_lines = 10, std::size_t max_chars = 2000)
{
  std::vector<std::string> lines;
  std::istringstream       in(output);
  std::string              line;
  while (std::getline(in, line))
  {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.find_first_not_of(" \t") != std::string::npos)
      lines.push_back(line);
  }
  std::string tail;
  std::size_t first = lines.size() > max_lines ? lines.size() - max_lines : 0;
  for (std::size_t i = first; i < lines.size(); ++i)
  {
    tail += lines[i];
    if (i + 1 < lines.size())
      tail += "\n";
  }
  if (tail.size() > max_chars)
    tail = "..." + tail.substr(tail.size() - max_chars);
  return tail;
}
} // namespace antsr_run_detail

template <typename Routine>
SEXP
antsr_run(const std::string & name, Routine routine, const std::vector<std::string> & args)
{
  std::string output;
  std::string thrown;
  bool        threw = false;
  int         status = 0;
  {
    antsr_run_detail::capture_scope scope(output);
    antsr_run_detail::console_buf   buf;
    std::ostream                    out(&buf);
    try
    {
      status = routine(args, &out);
    }
    catch (const std::exception & e)
    {
      threw = true;
      thrown = e.what();
    }
    catch (...)
    {
      threw = true;
      thrown = "unknown exception";
    }
  }
  if (threw)
  {
    Rcpp::stop(name + " failed: " + thrown);
  }
  if (status != 0 && !args.empty())
  {
    std::string printed = antsr_run_detail::last_lines(output);
    std::string msg = name + " failed (exit code " + std::to_string(status) + ")";
    if (!printed.empty())
      msg += ":\n" + printed;
    Rcpp::stop(msg);
  }
  return Rcpp::wrap(status);
}

#endif // ANTSR_RUN_H
