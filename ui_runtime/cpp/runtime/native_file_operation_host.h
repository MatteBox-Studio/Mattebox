#pragma once
#include "native_file_operations.h"

namespace NativeFileOperationHost {
// The public UI keeps its native Shell dialog and operation semantics. The
// in-process Shell engine is hosted in a disposable child so a stalled provider
// cannot retain its allocations or prevent the main application from exiting.
NativeFileOperations::Result transfer(const NativeFileOperations::Request &request,const std::function<bool()> &cancelled={});
int run(int argc,char **argv);
}
