"""Generate an owned-test-only copy of the native file-operation engine."""
from pathlib import Path
import sys


def main():
    source, output = map(Path, sys.argv[1:3])
    text = source.read_text(encoding="utf-8")
    substitutions = (
        ('#include "native_file_operations.h"',
         '#include "native_file_operations.h"\n#include "owned_native_phase_gate.h"'),
        ('IFACEMETHODIMP StartOperations()override{return check();}',
         'IFACEMETHODIMP StartOperations()override{ownedNativePhaseGate("perform");return check();}'),
        ('Result result;\n    if(cancelled&&cancelled())',
         'Result result;\n    ownedNativePhaseSelect(request.sources);\n    if(cancelled&&cancelled())'),
        ('if(traced)phase("source-item","begin",index);status=item(resolved,source.GetAddressOf());',
         'if(traced)phase("source-item","begin",index);ownedNativePhaseGate("source-item");status=item(resolved,source.GetAddressOf());'),
        ('if(traced)phase("attributes","begin",index);\n            const bool haveMetadata=',
         'if(traced)phase("attributes","begin",index);ownedNativePhaseGate("attributes");\n            const bool haveMetadata='),
    )
    for before, after in substitutions:
        if text.count(before) != 1:
            raise RuntimeError("native phase test source no longer matches its audited injection point")
        text = text.replace(before, after, 1)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
