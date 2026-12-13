// TransparentTaskbarTAP.dll: app.cpp loads it into explorer.exe through XAML diagnostics.
// It hides the Windows 11 taskbar's background rectangles and puts them back when the app's process ends.
// Everything here runs inside explorer.exe: an exception that escapes would crash the taskbar, so none may.
#include <unknwn.h>
#include <ocidl.h>
#include <xamlOM.h>
#include <mutex>
#include <thread>
#include <vector>
#undef GetCurrentTime  // windows.h macro that breaks the C++/WinRT headers
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include "clsid.h"

#pragma comment(linker, "/EXPORT:DllGetClassObject,PRIVATE")
#pragma comment(linker, "/EXPORT:DllCanUnloadNow,PRIVATE")

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
namespace wf = winrt::Windows::Foundation;
using winrt::Windows::System::DispatcherQueue;

struct Hidden {
    weak_ref<UIElement> element;
    wf::IInspectable original;  // the local Opacity value before we set it
    int64_t token;          // our Opacity change callback
    DispatcherQueue queue;  // the element's UI thread
};

static bool InTaskbarBackground(DependencyObject e) {
    while ((e = Media::VisualTreeHelper::GetParent(e)))
        if (get_class_name(e) == L"Taskbar.TaskbarBackground") return true;
    return false;
}

struct Tap : implements<Tap, IObjectWithSite, IVisualTreeServiceCallback2, non_agile> {
    com_ptr<IXamlDiagnostics> diag;
    std::mutex lock;
    std::vector<Hidden> hidden;
    bool stopped = false;

    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site) noexcept override try {
        diag = nullptr;
        if (!site) return S_OK;
        check_hresult(site->QueryInterface(IID_PPV_ARGS(diag.put())));
        BSTR data = nullptr;  // the app's process id
        check_hresult(diag->GetInitializationData(&data));
        DWORD pid = wcstoul(data ? data : L"", nullptr, 10);
        SysFreeString(data);
        handle app{OpenProcess(SYNCHRONIZE, FALSE, pid)};
        if (!app) return HRESULT_FROM_WIN32(GetLastError());
        // Advising from the thread that calls SetSite hangs explorer, so do it from our own thread.
        std::thread([self = get_strong(), app = std::move(app)] {
            try {
                init_apartment();
                auto tree = self->diag.as<IVisualTreeService3>();
                check_hresult(tree->AdviseVisualTreeChange(self.get()));
                WaitForSingleObject(app.get(), INFINITE);  // app exited, crashed or was killed
                self->Restore();
                tree->UnadviseVisualTreeChange(self.get());
            } catch (...) {}
        }).detach();
        return S_OK;
    } catch (...) {
        return to_hresult();
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void** out) noexcept override {
        *out = nullptr;
        return diag ? diag->QueryInterface(riid, out) : E_FAIL;
    }

    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation, VisualElement e, VisualMutationType type) noexcept override try {
        if (type != Add || !e.Type || !e.Name) return S_OK;
        bool preview = !wcscmp(e.Type, L"Windows.UI.Xaml.Controls.Border") && !wcscmp(e.Name, L"HoverFlyoutBackground");
        if (!preview && (wcscmp(e.Type, L"Windows.UI.Xaml.Shapes.Rectangle") ||
                         (wcscmp(e.Name, L"BackgroundFill") && wcscmp(e.Name, L"BackgroundStroke"))))
            return S_OK;
        wf::IInspectable obj;
        check_hresult(diag->GetIInspectableFromHandle(e.Handle, reinterpret_cast<::IInspectable**>(put_abi(obj))));
        if (preview) {
            Tint(obj.as<Controls::Border>());
            return S_OK;
        }
        auto el = obj.as<FrameworkElement>();
        if (InTaskbarBackground(el)) {
            Hide(el);
            return S_OK;
        }
        // Template parts are added before their template joins the control, so check again once loaded.
        auto token = std::make_shared<event_token>();
        *token = el.Loaded([self = get_strong(), token](wf::IInspectable const& sender, RoutedEventArgs const&) {
            try {
                auto fe = sender.as<FrameworkElement>();
                fe.Loaded(*token);
                if (InTaskbarBackground(fe)) self->Hide(fe);
            } catch (...) {}
        });
        return S_OK;
    } catch (...) {
        return to_hresult();
    }

    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept override { return S_OK; }

    // Runs on the element's UI thread. Opacity 0 keeps the area clickable, unlike a null brush.
    void Hide(UIElement const& el) {
        std::lock_guard guard(lock);
        if (stopped) return;
        for (auto& h : hidden)
            if (h.element.get() == el) return;  // added again after a move
        auto original = el.ReadLocalValue(UIElement::OpacityProperty());
        el.Opacity(0);
        auto token = el.RegisterPropertyChangedCallback(UIElement::OpacityProperty(), [](DependencyObject const& o, DependencyProperty const&) {
            try {
                auto e = o.as<UIElement>();
                if (e.Opacity() != 0) e.Opacity(0);  // explorer reset it
            } catch (...) {}
        });
        hidden.push_back({make_weak(el), original, token, DispatcherQueue::GetForCurrentThread()});
    }

    // The hover preview's background is a TaskbarBackground too, so Hide clears it; this puts a see-through tint behind it
    // so its title stays readable. No blur: a HostBackdrop AcrylicBrush only draws its solid fallback color in this popup.
    // Not restored: once Restore shows the preview's own fill again it covers this, and the preview is rebuilt on every hover.
    void Tint(Controls::Border const& border) {
        std::lock_guard guard(lock);
        if (stopped) return;
        border.Background(Media::SolidColorBrush(border.ActualTheme() == ElementTheme::Light
                                                     ? winrt::Windows::UI::Color{0xA6, 0xFC, 0xFC, 0xFC}
                                                     : winrt::Windows::UI::Color{0xA6, 0x2C, 0x2C, 0x2C}));  // 65% opaque
    }

    void Restore() {
        std::lock_guard guard(lock);
        stopped = true;
        for (auto& h : hidden)
            if (h.queue)
                h.queue.TryEnqueue([h] {
                    try {
                        auto el = h.element.get();
                        if (!el) return;
                        el.UnregisterPropertyChangedCallback(UIElement::OpacityProperty(), h.token);
                        if (h.original == DependencyProperty::UnsetValue())
                            el.ClearValue(UIElement::OpacityProperty());
                        else
                            el.SetValue(UIElement::OpacityProperty(), h.original);
                    } catch (...) {}
                });
        hidden.clear();
    }
};

struct Factory : implements<Factory, IClassFactory, non_agile> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** out) noexcept override try {
        *out = nullptr;
        return outer ? CLASS_E_NOAGGREGATION : make_self<Tap>()->QueryInterface(riid, out);
    } catch (...) {
        return to_hresult();
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override { return S_OK; }
};

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** out) try {
    *out = nullptr;
    return clsid == CLSID_Tap ? make_self<Factory>()->QueryInterface(riid, out) : CLASS_E_CLASSNOTAVAILABLE;
} catch (...) {
    return to_hresult();
}

// XAML keeps our callbacks, so explorer must never unload us.
STDAPI DllCanUnloadNow() { return S_FALSE; }
