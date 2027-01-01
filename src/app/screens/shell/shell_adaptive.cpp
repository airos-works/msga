// Phones and tablets: the layouts of the OS's touch presentation (shell.h,
// Shell::Layout), what a phone shows and its Back buttons.
//
// Everything here is a view of the same shell: the same conversation,
// thread, drafts and history in the same widgets, shown and hidden. The
// views the rest of the shell toggles (the header, the composer, the
// pages) keep their own state; the layout works on the containers around
// them (the list column, the content, the conversation's chrome, the
// message area) and on sizes, and puts the desktop's back as they were.
#include "screens/shell/shell.h"

#include "screens/shell/activity_page.h"
#include "screens/shell/header.h"
#include "screens/shell/overview_page.h"
#include "screens/shell/saved_page.h"
#include "screens/shell/scheduled_page.h"
#include "screens/shell/teammate_page.h"
#include "screens/shell/threads_page.h"

#include <algorithm>

using namespace ui;

namespace shell {

namespace {

// The message area's minimum (the desktop's), and the narrowest thread a
// tablet puts beside it rather than over it.
constexpr float kChatMinW = 360, kThreadMinW = 320;
// The tap target where the OS names none: Apple's 44 points.
constexpr float kDefaultTarget = 44;

// Style changes only where they change something (style() marks the
// layout dirty).
void setFlex(View *v, float grow, float shrink) {
    const Style &s = v->currentStyle();
    if (s.grow == grow && s.shrink == shrink)
        return;
    v->style().grow   = grow;
    v->style().shrink = shrink;
}

void setWidth(View *v, float w) {
    if (v->currentStyle().w != w)
        v->style().width(w);
}

void setMinW(View *v, float w) {
    if (v->currentStyle().minW != w)
        v->style().minW = w;
}

} // namespace

bool Shell::hasContent() const {
    return _current != model::kNoConv || teammateOpen() || pageOpen(Page::Activity) ||
           pageOpen(Page::Threads) || pageOpen(Page::Saved) || pageOpen(Page::Scheduled);
}

void Shell::focusComposer(Composer &c) {
    // A focused field brings the on-screen keyboard up over half the
    // screen: in the touch presentation the composer waits for a tap.
    if (!_win.native().mobileView())
        c.edit().focus();
}

void Shell::wireMobile() {
    auto back = [this](Clickable *b) {
        if (b)
            b->onClick = [this] { mobileBack(); };
    };
    back(_header->backButton());
    for (Page p : {Page::Activity, Page::Threads, Page::Saved, Page::Scheduled})
        if (OverviewPage *v = pageView(p))
            back(v->backButton());
    if (_teammatePage)
        back(_teammatePage->backButton());
}

#ifndef MSGA_MOBILE
bool Shell::mobileBack() {
    if (_layout == Layout::Desktop)
        return false;
    // A thread in the conversation's place: back to the conversation.
    if (threadOpen() && (_layout == Layout::Phone ? _phoneView == PhoneView::Thread : _threadOver)) {
        closeThread();
        return true;
    }
    if (_layout != Layout::Phone || _phoneView == PhoneView::List)
        return false;
    // The conversation stays open behind the list (unread from now on, as
    // it is not on screen), as a phone's chat app keeps it.
    _phoneView = PhoneView::List;
    applyLayout();
    return true;
}

#endif

void Shell::applyLayout() {
    if constexpr (kMobile)
        return;
    View *thread = threadArea();
    if (!_content || !_signedOut || !thread || !_sidebar)
        return; // still being built
    plat::Window &nat   = _win.native();
    const float   width = _win.size().w;
    const Layout  l     = !nat.mobileView()     ? Layout::Desktop
                          : width < kPhoneMaxW ? Layout::Phone
                                               : Layout::Tablet;
    const Layout  was   = _layout;
    if (l != was) {
        if (was == Layout::Desktop) { // the desktop's sizes, for its return
            _desktopListW   = _sidebar->currentStyle().w;
            _desktopThreadW = thread->currentStyle().w;
        }
        _layout = l;
        // A phone keeps on screen what was there.
        if (l == Layout::Phone)
            _phoneView = threadOpen()   ? PhoneView::Thread
                         : hasContent() ? PhoneView::Chat
                                        : PhoneView::List;
    }
    const bool mobile = l != Layout::Desktop, phone = l == Layout::Phone;
    const float target = nat.touchTarget();
    _sidebar->setTouchRows(mobile ? (target > 0 ? target : kDefaultTarget) : 0);
    _header->backButton()->setVisible(phone);
    for (Page p : {Page::Activity, Page::Threads, Page::Saved, Page::Scheduled})
        if (OverviewPage *v = pageView(p))
            v->backButton()->setVisible(phone);
    if (_teammatePage)
        _teammatePage->backButton()->setVisible(phone);

    if (!mobile) {
        if (was != Layout::Desktop) { // the desktop as it was left
            _navColumn->setVisible(true);
            setFlex(_navColumn, 0, 0);
            _content->setVisible(true);
            setWidth(_sidebar, _desktopListW);
            setFlex(_sidebar, 0, 0);
            for (View *v : {_content, _mainPane, _areaHost})
                setMinW(v, kChatMinW);
            _chatTop->setVisible(true);
            _areaHost->setVisible(true);
            setWidth(thread, _desktopThreadW);
            setFlex(thread, 0, 0);
            _splitter->setVisible(threadOpen());
            _listHandle->setVisible(_signedIn && !_waiting);
            _threadOver = false;
        }
        updateReading();
        return;
    }

    // What a phone shows: the view chosen, or the one under it where that
    // has gone (a thread closed, a conversation left).
    if (_phoneView == PhoneView::Thread && !threadOpen())
        _phoneView = PhoneView::Chat;
    if (_phoneView == PhoneView::Chat && !hasContent())
        _phoneView = PhoneView::List;
    // Signed out and while the first load waits, the rail stays beside
    // the page; otherwise a phone shows the list or what it opened.
    const bool live     = _signedIn && !_waiting;
    const bool listOnly = phone && live && _phoneView == PhoneView::List;
    const bool openOnly = phone && live && _phoneView != PhoneView::List;
    _navColumn->setVisible(!openOnly);
    setFlex(_navColumn, listOnly ? 1 : 0, 0);
    _content->setVisible(!listOnly);
    setWidth(_sidebar, listOnly ? kAuto : _desktopListW);
    setFlex(_sidebar, listOnly ? 1 : 0, listOnly ? 1 : 0);
    // Fingers can't drag the list's edge; a phone's conversation fills the
    // screen, however narrow.
    _listHandle->setVisible(false);
    for (View *v : {_content, _mainPane, _areaHost})
        setMinW(v, phone ? 0 : kChatMinW);

    // The thread: beside the conversation where both have room, else in
    // its place, with the thread panel's own header (its close is Back).
    const float rail    = std::max(0.f, _rail->currentStyle().w);
    const float beside  = width - rail - _desktopListW - kChatMinW;
    _threadOver         = threadOpen() && (phone || beside < kThreadMinW);
    _chatTop->setVisible(!_threadOver);
    _areaHost->setVisible(!_threadOver);
    _splitter->setVisible(threadOpen() && !_threadOver);
    if (_threadOver) {
        setWidth(thread, kAuto);
        setFlex(thread, 1, 1);
    } else {
        setWidth(thread, std::clamp(float(_settings.threadWidth), kThreadMinW, std::max(kThreadMinW, beside)));
        setFlex(thread, 0, 0);
    }
    updateReading();
}

} // namespace shell
