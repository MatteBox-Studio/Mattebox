#include "imported/crash_diagnostics.h"

int main(){
    int code=64;
    return NativeDiagnostics::runExitObserverIfRequested(&code)?code:64;
}
