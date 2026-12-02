// On Windows, ITK is linked statically into ANTsRCore.dll, and ITK's global
// ThreadPool can hang R:
//
// * At exit, ExitProcess terminates the pool's worker threads before this
//   DLL's static destructors run (DLL_PROCESS_DETACH). A statically linked
//   ITK still signals and waits for those threads, so R hangs after the
//   tests and the check times out.
// * On a mid-session unload (dyn.unload, pkgload::unload), the workers are
//   alive but cannot exit while the loader lock is held, so the
//   ThreadPool destructor's join() deadlocks. ITK has no public way to stop
//   the pool earlier, e.g. from R_unload_ANTsRCore.
//
// The Platform threader creates and joins its threads within each filter
// call, so no pool threads exist at exit or unload. Neither ANTs nor
// ANTsRCore creates a PoolMultiThreader or the ThreadPool directly.
// SetDoNotWaitForThreads(true) matches what ITK's own Windows DLL build
// does, in case anything still creates the pool.
#ifdef _WIN32
#include "itkMultiThreaderBase.h"
#include "itkThreadPool.h"

namespace
{
struct WindowsITKThreading
{
  WindowsITKThreading()
  {
    itk::MultiThreaderBase::SetGlobalDefaultThreader(itk::MultiThreaderBaseEnums::Threader::Platform);
    itk::ThreadPool::SetDoNotWaitForThreads(true);
  }
};
const WindowsITKThreading windowsITKThreading;
} // namespace
#endif
