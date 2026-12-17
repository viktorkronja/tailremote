#include "PanelState.h"
#include <cwchar>
#include <thread>

namespace panel_ui {

DialogState dialogs{};

// --- Direct Port Popover ---

void applyPortFromPopover() {
    if (!dialogs.portWindow || dialogs.portApplying)
        return;
    auto txt = getText(dialogs.portEdit);
    wchar_t *end = nullptr;
    auto portVal = std::wcstoul(txt.c_str(), &end, 10);
    if (txt.empty() || *end != L'\0' || portVal < 1024 || portVal > 65535 || portVal == 7443 || portVal == 17581) {
        dialogs.portHintText = T(tv::i18n::Key::DirectInvalidPort);
        dialogs.portHintError = true;
        InvalidateRect(dialogs.portWindow, nullptr, FALSE);
        return;
    }
    if (portVal == model.directPort) {
        DestroyWindow(dialogs.portWindow);
        return;
    }
    dialogs.portApplying = true;
    model.directPort = portVal;
    render();
    DestroyWindow(dialogs.portWindow);
    auto doc = tv::MutJsonDoc::object();
    doc.root().set("port", int(portVal));
    sendDirectAction(doc.dump());
}

namespace {

void drawPrimaryPopoverButton(const DRAWITEMSTRUCT &d) {
    ensureD2D();
    if (!theme.d2dRT) return;
    RECT r = d.rcItem;
    int bw = std::max(1L, r.right - r.left), bh = std::max(1L, r.bottom - r.top);
    HDC mem = CreateCompatibleDC(d.hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d.hDC, bw, bh);
    auto oldBmp = SelectObject(mem, bmp);
    RECT lr{0, 0, bw, bh};

    theme.d2dRT->BindDC(mem, &lr);
    theme.d2dRT->BeginDraw();
    theme.d2dRT->SetTransform(D2D1::Matrix3x2F::Identity());
    theme.d2dRT->Clear(d2dColor(theme.card));

    bool hot = (d.hwndItem == hotButton);
    bool pressed = (d.itemState & ODS_SELECTED) != 0;
    COLORREF topC = pressed ? RGB(32, 96, 212) : hot ? RGB(48, 120, 242) : RGB(45, 117, 240);
    COLORREF botC = pressed ? RGB(40, 106, 224) : hot ? RGB(66, 138, 252) : RGB(58, 130, 246);
    fillGradientButton(0.0f, 0.0f, float(bw), float(bh), pxf(8.0f), topC, botC, pressed ? 0.08f : 0.16f);
    drawText(getText(d.hwndItem), theme.fmtSemiBold.Get(), 0.0f, 0.0f, float(bw), float(bh), theme.accentText,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    theme.d2dRT->EndDraw();

    BitBlt(d.hDC, r.left, r.top, bw, bh, mem, 0, 0, SRCCOPY);
    if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = r;
        InflateRect(&focus, -px(4), -px(4));
        DrawFocusRect(d.hDC, &focus);
    }
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void applyPopoverDwmStyle(HWND w) {
    BOOL dark = theme.darkMode ? TRUE : FALSE;
    DwmSetWindowAttribute(w, 20, &dark, sizeof dark);
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(w, 33, &corner, sizeof corner);
    COLORREF border = theme.line;
    DwmSetWindowAttribute(w, 34, &border, sizeof border);
}

void paintPortPopover(HWND w) {
    ensureD2D();
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(w, &ps);
    RECT cr{};
    GetClientRect(w, &cr);
    int cw = std::max(1L, cr.right), ch = std::max(1L, cr.bottom);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, cw, ch);
    auto oldBmp = SelectObject(mem, bmp);

    if (theme.d2dRT) {
        RECT lr{0, 0, cw, ch};
        theme.d2dRT->BindDC(mem, &lr);
        theme.d2dRT->BeginDraw();
        theme.d2dRT->SetTransform(D2D1::Matrix3x2F::Identity());
        theme.d2dRT->Clear(d2dColor(theme.card));

        float pad = pxf(14.0f);
        drawText(T(tv::i18n::Key::DirectPortPopoverTitle), theme.fmtSemiBold.Get(), pad, pxf(12.0f),
                 float(cw) - pad * 2.0f, pxf(18.0f), theme.ink);

        // Rounded frame behind portEdit
        fillRoundRect(pad, pxf(36.0f), pxf(122.0f), pxf(28.0f), pxf(7.0f), theme.bg, theme.line, 1.0f, 1.0f);

        std::wstring hint = dialogs.portHintText.empty() ? T(tv::i18n::Key::DirectPortHint) : dialogs.portHintText;
        if (theme.dwFactory && theme.fmtSmall) {
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(theme.dwFactory->CreateTextLayout(hint.c_str(), UINT32(hint.size()), theme.fmtSmall.Get(),
                                                            float(cw) - pad * 2.0f, pxf(34.0f), &layout))) {
                layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                auto br = makeBrush(dialogs.portHintError ? RGB(224, 68, 62) : theme.muted);
                theme.d2dRT->DrawTextLayout(D2D1::Point2F(pad, pxf(72.0f)), layout.Get(), br.Get(),
                                            D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        theme.d2dRT->EndDraw();
    }

    BitBlt(dc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(w, &ps);
}

void layoutPortControls(HWND w, int s) {
    auto dpx = [s](int n) { return MulDiv(n, s * theme.textScale, 9600); };
    HFONT nextMono = CreateFontW(-dpx(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH,
                                 L"Consolas");
    if (nextMono) {
        if (dialogs.portEdit) SendMessageW(dialogs.portEdit, WM_SETFONT, (WPARAM)nextMono, TRUE);
        if (dialogs.portMonoFont) DeleteObject(dialogs.portMonoFont);
        dialogs.portMonoFont = nextMono;
    }
    auto mv = [&](HWND h, int x, int y, int cw, int ch) {
        if (h) MoveWindow(h, dpx(x), dpx(y), dpx(cw), dpx(ch), TRUE);
    };
    mv(dialogs.portEdit, 21, 41, 108, 18);
    mv(dialogs.portApplyBtn, 144, 36, 90, 28);
    InvalidateRect(w, nullptr, TRUE);
}
} // namespace

LRESULT CALLBACK portProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    switch (msg) {
    case WM_CREATE: {
        applyPopoverDwmStyle(w);
        auto curPort = std::to_wstring(model.directPort);
        dialogs.portEdit = CreateWindowExW(0, L"EDIT", curPort.c_str(),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                                           0, 0, 1, 1, w, (HMENU)(INT_PTR)PortEdit, GetModuleHandleW(nullptr), nullptr);
        dialogs.portApplyBtn = CreateWindowExW(0, L"BUTTON", T(tv::i18n::Key::DirectApplyBtn).c_str(),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, w,
                                               (HMENU)(INT_PTR)PortApply, GetModuleHandleW(nullptr), nullptr);
        SetWindowSubclass(dialogs.portApplyBtn, hoverProc, 1, 0);
        layoutPortControls(w, GetDpiForWindow(w));
        SendMessageW(dialogs.portEdit, EM_SETSEL, 0, -1);
        SetFocus(dialogs.portEdit);
        return 0;
    }
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<const RECT *>(b);
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        layoutPortControls(w, HIWORD(a));
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        SetBkColor((HDC)a, theme.bg);
        SetTextColor((HDC)a, theme.ink);
        return (LRESULT)theme.surfaceBrush;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paintPortPopover(w);
        return 0;
    case WM_DRAWITEM:
        drawPrimaryPopoverButton(*(DRAWITEMSTRUCT *)b);
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(a) == WA_INACTIVE) {
            DestroyWindow(w);
            return 0;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(a) == PortApply && HIWORD(a) == BN_CLICKED) {
            applyPortFromPopover();
            return 0;
        }
        break;
    case WM_DESTROY:
        if (dialogs.portMonoFont) { DeleteObject(dialogs.portMonoFont); dialogs.portMonoFont = nullptr; }
        dialogs.portEdit = nullptr;
        dialogs.portApplyBtn = nullptr;
        dialogs.portWindow = nullptr;
        return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}

void openPortPopover() {
    if (dialogs.portWindow) {
        DestroyWindow(dialogs.portWindow);
        return;
    }
    dialogs.portApplying = false;
    dialogs.portHintText.clear();
    dialogs.portHintError = false;
    RECT pr = controlScreenRect(DirPortPill);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(mainWindow, MONITOR_DEFAULTTONEAREST), &mi);
    int w = px(248), h = px(110);
    int x = std::clamp<int>(pr.left, mi.rcWork.left + 6, mi.rcWork.right - w - 6);
    int y = pr.bottom + px(6);
    if (y + h > mi.rcWork.bottom - 6)
        y = std::max<int>(mi.rcWork.top + 6, pr.top - h - px(6));
    dialogs.portWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, portClass, L"", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN,
                                         x, y, w, h, mainWindow, nullptr, GetModuleHandleW(nullptr), nullptr);
}

// --- Access Password & LAN Subnets Popover ---
// One small popover handles every password action (set, change, turn off, "always require")
// and the LAN / VPN subnet list. Everything that touches an existing password asks for it.

namespace {
using tv::i18n::Key;

bool popoverHasSecondField() { return dialogs.pwMode == PopoverMode::Change; }
bool popoverIsPassword() { return dialogs.pwMode != PopoverMode::Subnets; }
int popoverWidthDip() { return dialogs.pwMode == PopoverMode::Subnets ? 340 : 288; }
int popoverRows() { return popoverHasSecondField() ? 2 : 1; }

std::wstring popoverTitle() {
    switch (dialogs.pwMode) {
    case PopoverMode::Set: return T(Key::PasswordPopoverTitle);
    case PopoverMode::Change: return T(Key::PasswordChangeTitle);
    case PopoverMode::Remove: return T(Key::PasswordRemoveTitle);
    case PopoverMode::Always: return T(model.passwordAlways ? Key::PasswordAlwaysOffTitle : Key::PasswordAlwaysOnTitle);
    case PopoverMode::Subnets: return T(Key::SubnetsTitle);
    }
    return {};
}
std::wstring popoverHint() {
    switch (dialogs.pwMode) {
    case PopoverMode::Set: return T(Key::PasswordPopoverHint);
    case PopoverMode::Change: return T(Key::PasswordChangeHint);
    case PopoverMode::Remove: return T(Key::PasswordConfirmHint);
    case PopoverMode::Always: return T(Key::PasswordAlwaysHint);
    case PopoverMode::Subnets: return T(Key::SubnetsHint);
    }
    return {};
}
std::wstring popoverButton() {
    switch (dialogs.pwMode) {
    case PopoverMode::Set: return T(Key::PasswordSetBtn);
    case PopoverMode::Change: return T(Key::BtnChange);
    case PopoverMode::Remove: return T(Key::BtnTurnOff);
    case PopoverMode::Always: return T(model.passwordAlways ? Key::BtnTurnOff : Key::BtnTurnOn);
    case PopoverMode::Subnets: return T(Key::BtnSave);
    }
    return {};
}

void paintPasswordPopover(HWND w) {
    ensureD2D();
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(w, &ps);
    RECT cr{};
    GetClientRect(w, &cr);
    int cw = std::max(1L, cr.right), ch = std::max(1L, cr.bottom);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, cw, ch);
    auto oldBmp = SelectObject(mem, bmp);

    if (theme.d2dRT) {
        RECT lr{0, 0, cw, ch};
        theme.d2dRT->BindDC(mem, &lr);
        theme.d2dRT->BeginDraw();
        theme.d2dRT->SetTransform(D2D1::Matrix3x2F::Identity());
        theme.d2dRT->Clear(d2dColor(theme.card));

        float pad = pxf(14.0f);
        drawText(popoverTitle(), theme.fmtSemiBold.Get(), pad, pxf(12.0f), float(cw) - pad * 2.0f, pxf(18.0f),
                 theme.ink);
        const float fieldW = pxf(float(popoverWidthDip() - 112));
        for (int row = 0; row < popoverRows(); ++row)
            fillRoundRect(pad, pxf(36.0f + 34.0f * row), fieldW, pxf(28.0f), pxf(7.0f), theme.bg, theme.line, 1.0f,
                          1.0f);

        std::wstring hint = dialogs.pwHintText.empty() ? popoverHint() : dialogs.pwHintText;
        const float hintY = pxf(72.0f + 34.0f * (popoverRows() - 1));
        if (theme.dwFactory && theme.fmtSmall) {
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(theme.dwFactory->CreateTextLayout(hint.c_str(), UINT32(hint.size()), theme.fmtSmall.Get(),
                                                            float(cw) - pad * 2.0f, float(ch) - hintY, &layout))) {
                layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                auto br = makeBrush(dialogs.pwHintError ? RGB(224, 68, 62) : theme.muted);
                theme.d2dRT->DrawTextLayout(D2D1::Point2F(pad, hintY), layout.Get(), br.Get(),
                                            D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        theme.d2dRT->EndDraw();
    }

    BitBlt(dc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(w, &ps);
}

void layoutPasswordControls(HWND w, int s) {
    auto dpx = [s](int n) { return MulDiv(n, s * theme.textScale, 9600); };
    auto mv = [&](HWND h, int x, int y, int cw, int ch) {
        if (h) MoveWindow(h, dpx(x), dpx(y), dpx(cw), dpx(ch), TRUE);
    };
    HFONT nextFont = CreateFontW(-dpx(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH,
                                 L"Segoe UI");
    if (nextFont) {
        for (HWND e : {dialogs.pwEdit, dialogs.pwEdit2})
            if (e) SendMessageW(e, WM_SETFONT, (WPARAM)nextFont, TRUE);
        if (dialogs.pwFont) DeleteObject(dialogs.pwFont);
        dialogs.pwFont = nextFont;
    }
    const int fieldW = popoverWidthDip() - 112;
    mv(dialogs.pwEdit, 21, 41, fieldW - 14, 18);
    mv(dialogs.pwEdit2, 21, 75, fieldW - 14, 18);
    mv(dialogs.pwApplyBtn, fieldW + 24, 36 + 34 * (popoverRows() - 1), 76, 28);
    InvalidateRect(w, nullptr, TRUE);
}

void showPopoverError(const std::wstring &msg) {
    dialogs.pwHintText = msg;
    dialogs.pwHintError = true;
    if (dialogs.pwWindow) InvalidateRect(dialogs.pwWindow, nullptr, FALSE);
}

void wipe(std::wstring &s) {
    SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
    s.clear();
}

void submitPopover() {
    if (dialogs.pwBusy || !dialogs.pwEdit) return;
    std::wstring first = getText(dialogs.pwEdit);
    std::wstring second = dialogs.pwEdit2 ? getText(dialogs.pwEdit2) : std::wstring();
    auto doc = tv::MutJsonDoc::object();
    auto root = doc.root();
    const auto mode = dialogs.pwMode;
    bool expectRequired = model.passwordRequired, expectAlways = model.passwordAlways;
    switch (mode) {
    case PopoverMode::Set:
        if (first.size() < 4) { wipe(first); return showPopoverError(T(Key::PasswordTooShort)); }
        root.set("accessPassword", tv::i18n::toUtf8(first));
        expectRequired = true;
        break;
    case PopoverMode::Change:
        if (first.empty()) { wipe(first); wipe(second); return showPopoverError(T(Key::PasswordConfirmHint)); }
        if (second.size() < 4) { wipe(first); wipe(second); return showPopoverError(T(Key::PasswordTooShort)); }
        root.set("currentPassword", tv::i18n::toUtf8(first)).set("accessPassword", tv::i18n::toUtf8(second));
        break;
    case PopoverMode::Remove:
        if (first.empty()) { wipe(first); return showPopoverError(T(Key::PasswordConfirmHint)); }
        root.set("currentPassword", tv::i18n::toUtf8(first)).set("accessPassword", "");
        expectRequired = expectAlways = false;
        break;
    case PopoverMode::Always:
        if (first.empty()) { wipe(first); return showPopoverError(T(Key::PasswordConfirmHint)); }
        root.set("currentPassword", tv::i18n::toUtf8(first)).set("accessPasswordAlways", !model.passwordAlways);
        expectAlways = !model.passwordAlways;
        break;
    case PopoverMode::Subnets:
        root.set("lanSubnets", tv::i18n::toUtf8(first));
        break;
    }
    wipe(first);
    wipe(second);
    std::string payload = doc.dump();
    dialogs.pwBusy = true;
    dialogs.pwHintText.clear();
    dialogs.pwHintError = false;
    if (dialogs.pwApplyBtn) EnableWindow(dialogs.pwApplyBtn, FALSE);
    InvalidateRect(dialogs.pwWindow, nullptr, FALSE);
    HWND owner = mainWindow;
    std::thread([owner, mode, expectRequired, expectAlways, payload = std::move(payload)]() mutable {
        auto result = std::make_unique<PopoverResult>();
        result->mode = mode;
        result->passwordRequired = expectRequired;
        result->passwordAlways = expectAlways;
        result->error = postSettingsDetailed(payload);
        SecureZeroMemory(payload.data(), payload.size());
        if (PostMessageW(owner, passwordDone, 0, LPARAM(result.get()))) result.release();
    }).detach();
}

LRESULT CALLBACK pwEditProc(HWND h, UINT msg, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    if (msg == WM_KEYDOWN && a == VK_RETURN) {
        if (h == dialogs.pwEdit && dialogs.pwEdit2) SetFocus(dialogs.pwEdit2);
        else submitPopover();
        return 0;
    }
    if (msg == WM_KEYDOWN && a == VK_ESCAPE) {
        if (dialogs.pwWindow) DestroyWindow(dialogs.pwWindow);
        return 0;
    }
    if (msg == WM_CHAR && (a == L'\r' || a == 27)) return 0;
    return DefSubclassProc(h, msg, a, b);
}

HWND makePopoverEdit(HWND parent, int id, bool password, const std::wstring &cue, const std::wstring &text) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (password ? ES_PASSWORD : 0);
    HWND e = CreateWindowExW(0, L"EDIT", text.c_str(), style, 0, 0, 1, 1, parent, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(e, EM_LIMITTEXT, password ? 256 : 1024, 0);
    if (!cue.empty()) SendMessageW(e, EM_SETCUEBANNER, TRUE, (LPARAM)cue.c_str());
    SetWindowSubclass(e, pwEditProc, 1, 0);
    return e;
}
} // namespace

void finishPopover(const PopoverResult &result) {
    dialogs.pwBusy = false;
    if (result.error.empty()) {
        if (result.mode != PopoverMode::Subnets) {
            model.passwordRequired = result.passwordRequired;
            model.passwordAlways = result.passwordAlways;
        }
        if (dialogs.pwWindow) DestroyWindow(dialogs.pwWindow);
        return;
    }
    const std::wstring msg = tv::i18n::toWide(result.error);
    if (dialogs.pwWindow && dialogs.pwMode == result.mode) {
        if (dialogs.pwApplyBtn) EnableWindow(dialogs.pwApplyBtn, TRUE);
        showPopoverError(msg);
        if (dialogs.pwEdit) {
            SetWindowTextW(dialogs.pwEdit, L"");
            SetFocus(dialogs.pwEdit);
        }
    } else {
        MessageBoxW(mainWindow, msg.c_str(), T(Key::AppTitle).c_str(), MB_ICONWARNING);
    }
}

LRESULT CALLBACK pwProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    switch (msg) {
    case WM_CREATE: {
        applyPopoverDwmStyle(w);
        const auto mode = dialogs.pwMode;
        if (mode == PopoverMode::Subnets) {
            dialogs.pwEdit = makePopoverEdit(w, PwEdit, false, L"192.168.0.0/24", model.lanSubnets);
        } else {
            const bool needsCurrent = mode != PopoverMode::Set;
            dialogs.pwEdit = makePopoverEdit(w, PwEdit, true,
                                             T(needsCurrent ? Key::PasswordCurrentCue : Key::PasswordNewCue), L"");
            if (mode == PopoverMode::Change)
                dialogs.pwEdit2 = makePopoverEdit(w, PwEdit2, true, T(Key::PasswordNewCue), L"");
        }
        dialogs.pwApplyBtn = CreateWindowExW(0, L"BUTTON", popoverButton().c_str(),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, w,
                                             (HMENU)(INT_PTR)PwApply, GetModuleHandleW(nullptr), nullptr);
        SetWindowSubclass(dialogs.pwApplyBtn, hoverProc, 1, 0);
        layoutPasswordControls(w, GetDpiForWindow(w));
        SetFocus(dialogs.pwEdit);
        if (mode == PopoverMode::Subnets) SendMessageW(dialogs.pwEdit, EM_SETSEL, 0, -1);
        return 0;
    }
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<const RECT *>(b);
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        layoutPasswordControls(w, HIWORD(a));
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        SetBkColor((HDC)a, theme.bg);
        SetTextColor((HDC)a, theme.ink);
        return (LRESULT)theme.surfaceBrush;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paintPasswordPopover(w);
        return 0;
    case WM_DRAWITEM:
        drawPrimaryPopoverButton(*(DRAWITEMSTRUCT *)b);
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(a) == WA_INACTIVE && !dialogs.pwBusy) {
            DestroyWindow(w);
            return 0;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(a) == PwApply && HIWORD(a) == BN_CLICKED) {
            submitPopover();
            return 0;
        }
        break;
    case WM_DESTROY:
        for (HWND e : {dialogs.pwEdit, dialogs.pwEdit2})
            if (e) RemoveWindowSubclass(e, pwEditProc, 1);
        if (dialogs.pwFont) { DeleteObject(dialogs.pwFont); dialogs.pwFont = nullptr; }
        dialogs.pwEdit = nullptr;
        dialogs.pwEdit2 = nullptr;
        dialogs.pwApplyBtn = nullptr;
        dialogs.pwWindow = nullptr;
        return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}

void openPasswordPopover(PopoverMode mode, int anchorId) {
    if (dialogs.pwWindow) {
        DestroyWindow(dialogs.pwWindow);
        if (dialogs.pwMode == mode) return;
    }
    if (dialogs.pwBusy) return;
    dialogs.pwMode = mode;
    dialogs.pwHintText.clear();
    dialogs.pwHintError = false;
    RECT pr = controlScreenRect(anchorId);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(mainWindow, MONITOR_DEFAULTTONEAREST), &mi);
    int w = px(popoverWidthDip()), h = px(124 + 34 * (popoverRows() - 1) + (mode == PopoverMode::Subnets ? 18 : 0));
    int x = std::clamp<int>(pr.left, mi.rcWork.left + 6, mi.rcWork.right - w - 6);
    int y = mode == PopoverMode::Subnets ? pr.bottom + px(6) : pr.top - h - px(6);
    if (y < mi.rcWork.top + 6 || y + h > mi.rcWork.bottom - 6)
        y = mode == PopoverMode::Subnets ? std::max<int>(mi.rcWork.top + 6, pr.top - h - px(6))
                                         : std::min<int>(mi.rcWork.bottom - h - 6, pr.bottom + px(6));
    dialogs.pwWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, pwClass, L"", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN,
                                       x, y, w, h, mainWindow, nullptr, GetModuleHandleW(nullptr), nullptr);
}

// --- Virtual Display Driver Install Dialog ---

namespace {
void paintVddDialog(HWND w) {
    ensureD2D();
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(w, &ps);
    RECT cr{};
    GetClientRect(w, &cr);
    int cw = std::max(1L, cr.right), ch = std::max(1L, cr.bottom);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, cw, ch);
    auto oldBmp = SelectObject(mem, bmp);

    if (theme.d2dRT) {
        RECT lr{0, 0, cw, ch};
        theme.d2dRT->BindDC(mem, &lr);
        theme.d2dRT->BeginDraw();
        theme.d2dRT->SetTransform(D2D1::Matrix3x2F::Identity());
        theme.d2dRT->Clear(d2dColor(theme.card));

        auto edgeBr = makeBrush(theme.line, theme.highContrast ? 1.0f : theme.darkMode ? 0.85f : 1.0f);
        theme.d2dRT->DrawRectangle(D2D1::RectF(0.5f, 0.5f, float(cw) - 0.5f, float(ch) - 0.5f), edgeBr.Get(), 1.0f);

        float iconSz = pxf(38.0f);
        drawBrandIcon(pxf(20.0f), pxf(20.0f), iconSz, iconSz);

        float textX = pxf(72.0f);
        float textW = float(cw) - textX - pxf(20.0f);
        drawText(T(tv::i18n::Key::VddDialogTitle), theme.fmtHost.Get(), textX, pxf(18.0f), textW, pxf(22.0f), theme.ink);

        ComPtr<IDWriteTextLayout> bodyLayout;
        auto bodyStr = T(tv::i18n::Key::VddDialogBody);
        if (theme.fmtRegular &&
            SUCCEEDED(theme.dwFactory->CreateTextLayout(bodyStr.c_str(), UINT32(bodyStr.size()),
                                                        theme.fmtRegular.Get(), textW, pxf(48.0f), &bodyLayout))) {
            bodyLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            bodyLayout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, pxf(18.5f), pxf(14.5f));
            auto br = makeBrush(theme.muted);
            theme.d2dRT->DrawTextLayout(D2D1::Point2F(textX, pxf(44.0f)), bodyLayout.Get(), br.Get(),
                                        D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }

        auto statusStr = dialogs.vddStatusLbl ? getText(dialogs.vddStatusLbl) : L"";
        if (!statusStr.empty()) {
            float statusW = dialogs.vddBusy ? (float(cw) - pxf(40.0f)) : (float(cw) - pxf(230.0f));
            drawText(statusStr, theme.fmtSmall.Get(), pxf(20.0f), pxf(102.0f), statusW, pxf(24.0f), theme.accent);
        }

        theme.d2dRT->EndDraw();
    }

    BitBlt(dc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(w, &ps);
}

void drawVddButton(const DRAWITEMSTRUCT &d) {
    ensureD2D();
    if (!theme.d2dRT) return;
    RECT r = d.rcItem;
    int bw = std::max(1L, r.right - r.left), bh = std::max(1L, r.bottom - r.top);
    HDC mem = CreateCompatibleDC(d.hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d.hDC, bw, bh);
    auto oldBmp = SelectObject(mem, bmp);
    RECT lr{0, 0, bw, bh};

    theme.d2dRT->BindDC(mem, &lr);
    theme.d2dRT->BeginDraw();
    theme.d2dRT->SetTransform(D2D1::Matrix3x2F::Identity());
    theme.d2dRT->Clear(d2dColor(theme.card));

    bool primary = (d.CtlID == VddInstall);
    bool hot = (d.hwndItem == hotButton);
    bool pressed = (d.itemState & ODS_SELECTED) != 0;
    bool enabled = !(d.itemState & ODS_DISABLED);
    COLORREF fg = !enabled ? theme.muted : primary ? theme.accentText : theme.ink;

    if (primary && enabled) {
        COLORREF topC = pressed ? RGB(32, 96, 212) : hot ? RGB(48, 120, 242) : RGB(45, 117, 240);
        COLORREF botC = pressed ? RGB(40, 106, 224) : hot ? RGB(66, 138, 252) : RGB(58, 130, 246);
        fillGradientButton(0.0f, 0.0f, float(bw), float(bh), pxf(8.0f), topC, botC, pressed ? 0.08f : 0.16f);
    } else {
        COLORREF fill = !enabled ? theme.bg : pressed ? theme.tint : hot ? theme.btnHover : theme.bg;
        COLORREF edge = !enabled ? theme.line : hot ? theme.muted : theme.line;
        fillRoundRect(0.0f, 0.0f, float(bw), float(bh), pxf(8.0f), fill, edge, 1.0f, 1.0f);
    }
    drawText(getText(d.hwndItem), theme.fmtSemiBold.Get(), 0.0f, 0.0f, float(bw), float(bh), fg,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    theme.d2dRT->EndDraw();

    BitBlt(d.hDC, r.left, r.top, bw, bh, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void layoutVddControls(HWND w, int s) {
    auto dpx = [s](int n) { return MulDiv(n, s * theme.textScale, 9600); };
    RECT cr{};
    GetClientRect(w, &cr);
    int cw = cr.right, ch = cr.bottom;
    int btnH = dpx(32), pad = dpx(20), gap = dpx(8);
    int installW = dpx(104), cancelW = dpx(78);
    int btnY = ch - pad - btnH;
    if (dialogs.vddInstallBtn) MoveWindow(dialogs.vddInstallBtn, cw - pad - installW, btnY, installW, btnH, TRUE);
    if (dialogs.vddCancelBtn) MoveWindow(dialogs.vddCancelBtn, cw - pad - installW - gap - cancelW, btnY, cancelW, btnH, TRUE);
    InvalidateRect(w, nullptr, TRUE);
}
} // namespace

LRESULT CALLBACK vddProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    switch (msg) {
    case WM_CREATE: {
        BOOL dark = theme.darkMode ? TRUE : FALSE;
        DwmSetWindowAttribute(w, 20, &dark, sizeof dark);
        DWORD corner = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(w, 33, &corner, sizeof corner);

        dialogs.vddStatusLbl = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 1, 1, w, nullptr,
                                               GetModuleHandleW(nullptr), nullptr);
        dialogs.vddCancelBtn = CreateWindowExW(0, L"BUTTON", T(tv::i18n::Key::VddCancelBtn).c_str(),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, w,
                                               (HMENU)(INT_PTR)VddCancel, GetModuleHandleW(nullptr), nullptr);
        dialogs.vddInstallBtn = CreateWindowExW(0, L"BUTTON", T(tv::i18n::Key::VddInstallBtn).c_str(),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, w,
                                                (HMENU)(INT_PTR)VddInstall, GetModuleHandleW(nullptr), nullptr);
        SetWindowSubclass(dialogs.vddCancelBtn, hoverProc, 1, 0);
        SetWindowSubclass(dialogs.vddInstallBtn, hoverProc, 1, 0);
        layoutVddControls(w, GetDpiForWindow(w));
        return 0;
    }
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcW(w, msg, a, b);
        return hit == HTCLIENT ? HTCAPTION : hit;
    }
    case WM_SIZE:
        layoutVddControls(w, GetDpiForWindow(w));
        return 0;
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<const RECT *>(b);
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        layoutVddControls(w, HIWORD(a));
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paintVddDialog(w);
        return 0;
    case WM_DRAWITEM:
        drawVddButton(*(DRAWITEMSTRUCT *)b);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(a), code = HIWORD(a);
        if (code != BN_CLICKED)
            break;
        if (id == VddCancel && !dialogs.vddBusy) {
            DestroyWindow(w);
            return 0;
        }
        if (id == VddInstall && !dialogs.vddBusy) {
            dialogs.vddBusy = true;
            EnableWindow(dialogs.vddInstallBtn, FALSE);
            EnableWindow(dialogs.vddCancelBtn, FALSE);
            ShowWindow(dialogs.vddInstallBtn, SW_HIDE);
            ShowWindow(dialogs.vddCancelBtn, SW_HIDE);
            SetWindowTextW(dialogs.vddStatusLbl, T(tv::i18n::Key::VddDownloading).c_str());
            InvalidateRect(w, nullptr, FALSE);
            UpdateWindow(w);
            HWND owner = mainWindow;
            HWND dlg = w;
            std::thread([owner, dlg] {
                auto res = std::make_unique<tv::vdd::InstallResult>(
                    tv::vdd::downloadAndInstallDriver(dlg, 1920, 1080, true, [owner](const std::string &stage) {
                        WPARAM code = (stage == "downloading") ? 0 : (stage == "verifying") ? 1 : 2;
                        PostMessageW(owner, vddStageMsg, code, 0);
                    }));
                if (PostMessageW(owner, vddInstallDone, 0, (LPARAM)res.get()))
                    res.release();
            }).detach();
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (dialogs.vddBusy)
            return 0;
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        dialogs.vddStatusLbl = nullptr;
        dialogs.vddInstallBtn = nullptr;
        dialogs.vddCancelBtn = nullptr;
        dialogs.vddWindow = nullptr;
        return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}

void openVddDialog() {
    if (dialogs.vddWindow) {
        SetForegroundWindow(dialogs.vddWindow);
        return;
    }
    RECT r{};
    GetWindowRect(mainWindow, &r);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(mainWindow, MONITOR_DEFAULTTONEAREST), &mi);
    int w = std::min<int>(px(372), mi.rcWork.right - mi.rcWork.left);
    int h = std::min<int>(px(148), mi.rcWork.bottom - mi.rcWork.top);
    int x = std::clamp<int>((r.left + r.right - w) / 2, mi.rcWork.left, mi.rcWork.right - w);
    int y = std::clamp<int>((r.top + r.bottom - h) / 2, mi.rcWork.top, mi.rcWork.bottom - h);
    dialogs.vddWindow = CreateWindowExW(WS_EX_TOOLWINDOW, vddClass, L"",
                                        WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, x, y, w, h, mainWindow, nullptr,
                                        GetModuleHandleW(nullptr), nullptr);
}

void triggerVirtualDisplayAction() {
    if (dialogs.vddBusy || !model.reachable)
        return;
    if (model.hasVirtualDisplay) {
        dialogs.vddBusy = true;
        HWND owner = mainWindow;
        std::string vid = model.virtualDisplayId;
        std::thread([owner, vid] {
            auto err = removeVirtualDisplay(vid);
            auto *ptr = err ? new std::wstring(*err) : nullptr;
            if (!PostMessageW(owner, vddActionDone, 0, (LPARAM)ptr))
                delete ptr;
        }).detach();
        return;
    }
    if (!model.vddDriverInstalled) {
        openVddDialog();
        return;
    }
    dialogs.vddBusy = true;
    HWND owner = mainWindow;
    std::thread([owner] {
        auto err = createVirtualDisplay(1920, 1080, false);
        auto *ptr = err ? new std::wstring(*err) : nullptr;
        if (!PostMessageW(owner, vddActionDone, 1, (LPARAM)ptr))
            delete ptr;
    }).detach();
}

// --- Software Update ---

void startUpdateCheck(bool manual) {
    if (dialogs.updateCheckBusy || dialogs.updateApplyBusy)
        return;
    dialogs.updateCheckBusy = true;
    HWND owner = mainWindow;
    std::string lang = model.language;
    std::string skipped = model.skippedUpdateVersion;
    std::thread([owner, lang, manual, skipped] {
        bool hostReachable = false;
        auto result = std::make_unique<tv::updater::CheckResult>();
        if (auto hostDoc = requestHostUpdateCheck(manual, hostReachable)) {
            auto root = hostDoc->root();
            result->ok = root.boolean("ok", false);
            result->updateAvailable = root.boolean("updateAvailable", false);
            result->currentVersion = root.str("currentVersion", tv::updater::currentVersion());
            result->error = root.str("error");
            if (auto u = root["update"]; u.isObject()) {
                result->info.version = u.str("available");
                result->info.notes = u.str("notes");
            }
        } else if (!hostReachable) {
            *result = tv::updater::checkForUpdates(lang, manual, skipped);
        } else {
            result->currentVersion = tv::updater::currentVersion();
            result->error = "Host update check failed.";
        }
        if (PostMessageW(owner, updateChecked, manual ? 1 : 0, (LPARAM)result.get()))
            result.release();
    }).detach();
}

void startUpdateInstall() {
    if (dialogs.updateApplyBusy) return;
    dialogs.updateApplyBusy = true;
    model.updateState = "downloading";
    model.updateProgress = 0.0;
    render();

    HWND owner = mainWindow;
    auto fallbackInfo = dialogs.activeUpdateInfo;
    std::string lang = model.language;
    DWORD pid = GetCurrentProcessId();
    std::thread([owner, fallbackInfo, lang, pid] {
        bool hostReachable = false;
        auto started = startHostUpdateInstall(true, pid, hostReachable);
        auto result = std::make_unique<tv::updater::ApplyResult>();
        if (started) {
            bool sawInstalling = false;
            tv::updater::ApplyStage lastStage = tv::updater::ApplyStage::Downloading;
            int lastPermille = -1;
            const ULONGLONG deadline = GetTickCount64() + 10ULL * 60ULL * 1000ULL;
            while (GetTickCount64() < deadline) {
                Sleep(250);
                auto stDoc = fetchHostUpdateState();
                if (!stDoc) {
                    if (sawInstalling) {
                        result->ok = true;
                    } else {
                        result->error = "Lost connection to TailRemote host during update.";
                    }
                    break;
                }
                auto upd = stDoc->root()["update"];
                std::string phase = upd.str("state", "idle");
                if (phase == "downloading") {
                    int permille = std::clamp(int(upd.num("progress", 0.0) * 1000.0), 0, 1000);
                    if (lastStage != tv::updater::ApplyStage::Downloading || permille != lastPermille) {
                        lastStage = tv::updater::ApplyStage::Downloading;
                        lastPermille = permille;
                        PostMessageW(owner, updateStageMsg, static_cast<WPARAM>(lastStage), LPARAM(permille));
                    }
                } else if (phase == "verifying" && lastStage != tv::updater::ApplyStage::Verifying) {
                    lastStage = tv::updater::ApplyStage::Verifying;
                    PostMessageW(owner, updateStageMsg, static_cast<WPARAM>(lastStage), 1000);
                } else if (phase == "installing") {
                    sawInstalling = true;
                    if (lastStage != tv::updater::ApplyStage::Installing) {
                        lastStage = tv::updater::ApplyStage::Installing;
                        PostMessageW(owner, updateStageMsg, static_cast<WPARAM>(lastStage), 1000);
                    }
                } else if (phase == "error") {
                    result->error = upd.str("error", "Update failed.");
                    break;
                } else if (phase == "idle" || phase == "available") {
                    if (sawInstalling) {
                        result->ok = true;
                    } else {
                        result->error = "Update did not complete.";
                    }
                    break;
                }
            }
            if (!result->ok && result->error.empty()) {
                result->error = "Update timed out.";
            }
        } else if (!hostReachable) {
            std::optional<tv::updater::UpdateInfo> offlineInfo = fallbackInfo;
            if (!offlineInfo || offlineInfo->urls.empty() || offlineInfo->sha256.empty()) {
                auto refreshed = tv::updater::checkForUpdates(lang, true, "");
                if (refreshed.ok && refreshed.updateAvailable) {
                    offlineInfo = std::move(refreshed.info);
                } else {
                    result->error = refreshed.error.empty() ? "No update available." : refreshed.error;
                }
            }
            if (offlineInfo && !offlineInfo->urls.empty() && !offlineInfo->sha256.empty()) {
                *result = tv::updater::downloadAndApplyUpdate(
                    *offlineInfo, true, pid,
                    [owner](tv::updater::ApplyStage st) {
                        PostMessageW(owner, updateStageMsg, static_cast<WPARAM>(st), 0);
                    },
                    [owner](double p) {
                        int permille = std::clamp(int(p * 1000.0), 0, 1000);
                        PostMessageW(owner, updateStageMsg, static_cast<WPARAM>(tv::updater::ApplyStage::Downloading),
                                     LPARAM(permille));
                    });
            }
        } else {
            result->error = "No update available.";
        }
        if (PostMessageW(owner, updateApplied, 0, (LPARAM)result.get()))
            result.release();
    }).detach();
}

} // namespace panel_ui
