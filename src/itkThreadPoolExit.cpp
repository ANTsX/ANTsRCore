// On Windows, ITK is linked statically into ANTsRCore.dll. When R exits,
// ExitProcess terminates every worker thread of ITK's global ThreadPool
// before this DLL's static destructors run (DLL_PROCESS_DETACH). The
// ThreadPool destructor then waits for those threads to finish, which
// never happens, so R hangs after the tests and the check times out.
// ITK provides SetDoNotWaitForThreads for this case: ITK built as a
// static library and linked into a shared library on Windows.
#ifdef _WIN32
#include "itkThreadPool.h"

namespace
{
struct DoNotWaitForITKThreadsOnExit
{
  DoNotWaitForITKThreadsOnExit() { itk::ThreadPool::SetDoNotWaitForThreads(true); }
};
const DoNotWaitForITKThreadsOnExit doNotWaitForITKThreadsOnExit;
} // namespace
#endif
