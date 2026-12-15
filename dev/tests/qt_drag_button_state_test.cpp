#include "../tools/qt_windows_backend/drag_button_state.h"
#include <cstdlib>
#define assert(x) do { if (!(x)) std::abort(); } while (false)
int main() {
    { DragButtonState s; assert(s.choose(false,false,0,1)==1); assert(s.useOle); assert(s.choose(false,false,0,1)==1); assert(s.choose(false,false,0,0)==0); }
    { DragButtonState s; assert(s.choose(false,false,1,1)==1); assert(!s.useOle); assert(s.choose(false,false,0,1)==0); }
    { DragButtonState s; assert(s.choose(false,false,0,0)==0); assert(!s.decided); assert(s.choose(false,false,0,2)==2); assert(s.choose(false,false,0,0)==0); }
    { DragButtonState s; assert(s.choose(false,true,0,1)==2); assert(s.choose(false,true,0,2)==1); }
    { DragButtonState s; assert(s.choose(false,false,0,0x73)==31); assert(s.choose(false,false,0,0x11)==5); }
    { DragButtonState s; assert(s.choose(true,false,0,1)==0); assert(!s.decided); assert(s.choose(true,false,4,0)==4); }
    // Pen or touch classified by Qt as MouseDrag follows the OLE fallback.
    { DragButtonState s; assert(s.choose(false,false,0,1)==1); assert(s.choose(false,false,0,0)==0); }
    // An initially reliable async source retains upstream behavior, including
    // the ambiguous case where input access later changes across a boundary.
    { DragButtonState s; assert(s.choose(false,false,1,1)==1); assert(s.choose(false,false,0,1)==0); }
    { DragButtonState s; assert(s.choose(false,false,1,1)==1); assert(s.choose(false,false,0,1,true)==1); assert(s.useOle); assert(s.choose(false,false,0,0)==0); }
    { DragButtonState s; assert(s.choose(false,false,1,1)==1); assert(s.choose(false,false,0,1,true)==1); assert(s.choose(false,false,1,1)==1); assert(!s.useOle); assert(s.choose(false,false,0,1)==0); }
}
