#pragma once
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <functional>

// One message-only window observes Shell association invalidation for all owners.
class ShellAssociationObserver final {
public:
    explicit ShellAssociationObserver(std::function<void()> changed):m_changed(std::move(changed)){
        WNDCLASSW cls{};cls.lpfnWndProc=&windowProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=className();
        if(!RegisterClassW(&cls))return;m_classRegistered=true;
        m_window=CreateWindowExW(0,className(),L"",0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,this);
        if(!m_window)return;SHChangeNotifyEntry entry{nullptr,TRUE};
        m_registration=SHChangeNotifyRegister(m_window,SHCNRF_ShellLevel|SHCNRF_InterruptLevel|SHCNRF_NewDelivery,
                                              SHCNE_ASSOCCHANGED,notifyMessage(),1,&entry);
    }
    ~ShellAssociationObserver(){
        if(m_registration)SHChangeNotifyDeregister(m_registration);
        if(m_window)DestroyWindow(m_window);
        if(m_classRegistered)UnregisterClassW(className(),GetModuleHandleW(nullptr));
    }
    bool ready()const{return m_window&&m_registration;}
private:
    static constexpr UINT notifyMessage(){return WM_APP+0x372;}
    static const wchar_t *className(){return L"CRoundedFrame.ShellAssociationObserver";}
    static LRESULT CALLBACK windowProc(HWND window,UINT message,WPARAM wparam,LPARAM lparam){
        auto *self=reinterpret_cast<ShellAssociationObserver *>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE){const auto *create=reinterpret_cast<const CREATESTRUCTW *>(lparam);
            self=static_cast<ShellAssociationObserver *>(create->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(message==notifyMessage()&&self){LONG events=0;PIDLIST_ABSOLUTE *paths=nullptr;
            const auto lock=SHChangeNotification_Lock(reinterpret_cast<HANDLE>(wparam),DWORD(lparam),&paths,&events);
            if(!lock)return 0;SHChangeNotification_Unlock(lock);if(events&SHCNE_ASSOCCHANGED){const auto changed=self->m_changed;if(changed)changed();}return 0;}
        return DefWindowProcW(window,message,wparam,lparam);
    }
    std::function<void()> m_changed;HWND m_window=nullptr;ULONG m_registration=0;bool m_classRegistered=false;
};
#endif
