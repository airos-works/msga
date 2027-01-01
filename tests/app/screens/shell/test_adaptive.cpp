// The phone and tablet layouts (Shell::Layout): the OS's touch presentation
// coming and going (TestHooks::setMobileView, as air/OS Mobile does it),
// what a phone shows and how it goes back, a tablet's thread, and what the
// desktop gets back.
#include "app/fake/fake_backend.h"
#include "base/time.h"
#include "plat/testing.h"
#include "screens/shell/header.h"
#include "screens/shell/overview_page.h"
#include "screens/shell/shell.h"
#include "screens/shell/teammate_page.h"
#include "screens/shell/threads_page.h"
#include "support/test.h"

#ifdef MSGA_HAVE_MESSAGES
#include "app/screens/messages/image_cache.h"
#endif

#include <cmath>
#include <memory>

using namespace model;
using Layout    = shell::Shell::Layout;
using PhoneView = shell::Shell::PhoneView;

namespace {

ui::App &app() {
    static std::unique_ptr<ui::App> a = [] {
        std::string err;
        auto        p = ui::App::create(&err);
        if (!p)
            std::fprintf(stderr, "ui::App::create: %s\n", err.c_str());
        return p;
    }();
    return *a;
}

void pump(int n = 10) {
    for (int i = 0; i < n; ++i)
        app().pump(2);
}

plat::TestHooks &hooks() {
    return *app().platform().testHooks();
}

// A whole shell over the test fixture, on the desktop, the design channel
// open, the window in front.
struct Harness {
    Store             store;
    fake::FakeBackend backend{store, app().platform()};
#ifdef MSGA_HAVE_MESSAGES
    screens::ImageCache images{app().platform()};
    screens::Context    ctx{app(), store, backend, images, {}, {}, {}, {}, {}};
#else
    alignas(16) char noCache[16]{};
    screens::Context ctx{
        app(), store, backend, *reinterpret_cast<screens::ImageCache *>(noCache), {}, {}, {}, {}, {}
    };
#endif
    shell::Settings               settings;
    std::unique_ptr<ui::Window>   win;
    std::unique_ptr<shell::Shell> sh;

    // `phoneW`: the window is already a phone's when the shell is made (an
    // app launched in air/OS Mobile), and nothing is opened.
    explicit Harness(int phoneW = 0) {
        backend.setFixture(MSGA_TEST_ASSETS, base::fromLocal(2026, 9, 21, 16, 0));
        bool done = false;
        backend.connect([&](bool ok, const std::string &) { done = ok; });
        for (int i = 0; i < 200 && !done; ++i)
            app().pump(5);
        plat::WindowDesc d;
        d.size        = {1200, 800};
        d.decorations = plat::Decorations::Custom;
        d.mobileView  = true;
        win           = std::make_unique<ui::Window>(d);
        if (phoneW)
            hooks().setMobileView(win->native(), true, {phoneW, 800}, 45);
        sh = std::make_unique<shell::Shell>(ctx, *win, settings, std::string());
        if (!phoneW)
            sh->open(store.findConversation("C0DESIGN"));
        focus(true);
        pump();
    }
    ConvRef conv(const char *id) const { return store.findConversation(id); }
    void    focus(bool in) {
        plat::Event e;
        e.type   = in ? plat::EventType::FocusIn : plat::EventType::FocusOut;
        e.window = &win->native();
        win->handle(e);
    }
    // The OS's touch presentation, `w`×`h`; off: the desktop back.
    void mobile(bool on, int w = 0, int h = 0) {
        hooks().setMobileView(win->native(), on, {w, h}, 45);
        pump();
    }
    // A thread with replies in the design channel.
    Ts root() const { return backend.findTs(conv("C0DESIGN"), "Proposal B"); }
};

// On screen: it and every view above it shown.
bool shown(const ui::View *v) {
    for (; v; v = v->parent())
        if (!v->visible())
            return false;
    return true;
}

bool near(float a, float b) {
    return std::fabs(a - b) < 0.5f;
}

} // namespace

TEST("mobile: the desktop layout until the OS presents the window for touch") {
    Harness h;
    CHECK(h.sh->layout() == Layout::Desktop);
    CHECK(shown(&h.sh->sidebar()));
    CHECK(shown(&h.sh->header()));
    CHECK_FALSE(shown(h.sh->header().backButton()));
    CHECK(near(h.sh->sidebar().rowHeight(), 30));
    // 1180 wide: a tablet. 600: a phone.
    h.mobile(true, 1180, 820);
    CHECK(h.sh->layout() == Layout::Tablet);
    h.mobile(true, 390, 800);
    CHECK(h.sh->layout() == Layout::Phone);
    h.mobile(false);
    CHECK(h.sh->layout() == Layout::Desktop);
}

TEST("mobile: a window that starts on a phone starts with the phone's layout") {
    Harness h(390);
    CHECK(h.sh->layout() == Layout::Phone);
    CHECK(h.sh->phoneView() == PhoneView::List); // nothing open yet
    CHECK(shown(&h.sh->sidebar()));
    CHECK(near(h.sh->sidebar().rowHeight(), 45));
    h.sh->open(h.conv("C0DESIGN"));
    pump();
    CHECK(h.sh->phoneView() == PhoneView::Chat);
    CHECK_FALSE(shown(&h.sh->sidebar()));
    CHECK(shown(h.sh->header().backButton()));
}

TEST("mobile: a phone shows the conversation, the list behind Back, the thread over both") {
    Harness       h;
    const ConvRef design = h.conv("C0DESIGN"), eng = h.conv("C0ENG");
    // What was open stays on screen: the conversation, full width, with Back.
    h.mobile(true, 390, 800);
    REQUIRE(h.sh->layout() == Layout::Phone);
    CHECK(h.sh->phoneView() == PhoneView::Chat);
    CHECK(shown(&h.sh->header()));
    CHECK(shown(h.sh->header().backButton()));
    CHECK_FALSE(shown(&h.sh->sidebar()));
    CHECK(near(h.sh->header().width(), 390));
    // Back: the list (with the rail), the rest of the width; rows for fingers.
    h.sh->header().backButton()->onClick();
    pump();
    CHECK(h.sh->phoneView() == PhoneView::List);
    CHECK(shown(&h.sh->sidebar()));
    CHECK_FALSE(shown(&h.sh->header()));
    CHECK(h.sh->sidebar().width() > 390 - 64 - 1);
    CHECK(near(h.sh->sidebar().rowHeight(), 45));
    CHECK(h.sh->current() == design); // still open behind the list
    CHECK_FALSE(h.sh->mobileBack());  // nowhere further back
    // A row: its conversation.
    h.sh->open(eng);
    pump();
    CHECK(h.sh->phoneView() == PhoneView::Chat);
    CHECK(shown(&h.sh->header()));
    // A thread takes the whole screen; its Back is the conversation.
    h.sh->open(design);
    h.sh->openThread(design, h.root());
    pump();
    CHECK(h.sh->phoneView() == PhoneView::Thread);
    CHECK(h.sh->threadOverChat());
    REQUIRE(h.sh->threadPanel());
    CHECK(shown(h.sh->threadPanel()));
    CHECK(near(h.sh->threadPanel()->width(), 390));
    CHECK_FALSE(shown(&h.sh->header()));
    CHECK(h.sh->mobileBack());
    pump();
    CHECK_FALSE(h.sh->threadOpen());
    CHECK(h.sh->phoneView() == PhoneView::Chat);
    CHECK(shown(&h.sh->header()));
    CHECK(h.sh->mobileBack());
    CHECK(h.sh->phoneView() == PhoneView::List);
}

TEST("mobile: a phone's overview pages and switches of workspace go through the list") {
    Harness h;
    h.mobile(true, 390, 800);
    REQUIRE(h.sh->threadsPage());
    h.sh->showPage(shell::Shell::Page::Threads);
    pump();
    CHECK(h.sh->phoneView() == PhoneView::Chat);
    CHECK(shown(h.sh->threadsPage()));
    CHECK(shown(h.sh->threadsPage()->backButton()));
    CHECK_FALSE(shown(&h.sh->sidebar()));
    h.sh->threadsPage()->backButton()->onClick();
    pump();
    CHECK(h.sh->phoneView() == PhoneView::List);
    CHECK(shown(&h.sh->sidebar()));
    // Another workspace: nothing open, the list.
    h.sh->open(h.conv("C0ENG"));
    h.sh->leaveWorkspace();
    pump();
    CHECK(h.sh->phoneView() == PhoneView::List);
    CHECK(shown(&h.sh->sidebar()));
}

TEST("mobile: a swipe to the right goes back on a phone") {
    Harness h;
    h.mobile(true, 390, 800);
    REQUIRE(h.sh->phoneView() == PhoneView::Chat);
    auto &t = hooks();
    if (!t.injectPointerMove(h.win->native(), {200, 400})) {
        std::printf("  SKIP: no pointer injection\n");
        return;
    }
    t.injectPhasedScroll(h.win->native(), 0, 0, plat::ScrollPhase::Begin);
    t.injectPhasedScroll(h.win->native(), -80, 0, plat::ScrollPhase::Update);
    t.injectPhasedScroll(h.win->native(), -80, 0, plat::ScrollPhase::Update);
    t.injectPhasedScroll(h.win->native(), 0, 0, plat::ScrollPhase::End);
    pump();
    CHECK(h.sh->phoneView() == PhoneView::List);
    CHECK(shown(&h.sh->sidebar()));
}

TEST("mobile: a tablet keeps the list; a thread goes beside the chat, or over it in portrait") {
    Harness       h;
    const ConvRef design = h.conv("C0DESIGN");
    h.mobile(true, 1180, 820);
    REQUIRE(h.sh->layout() == Layout::Tablet);
    CHECK(shown(&h.sh->sidebar()));
    CHECK(shown(&h.sh->header()));
    CHECK_FALSE(shown(h.sh->header().backButton()));
    CHECK(near(h.sh->sidebar().rowHeight(), 45));
    h.sh->openThread(design, h.root());
    pump();
    CHECK_FALSE(h.sh->threadOverChat());
    CHECK(shown(h.sh->threadPanel()));
    CHECK(shown(&h.sh->header()));
    // Portrait: no room beside it.
    h.mobile(true, 820, 1180);
    CHECK(h.sh->layout() == Layout::Tablet);
    CHECK(h.sh->threadOverChat());
    CHECK(shown(h.sh->threadPanel()));
    CHECK_FALSE(shown(&h.sh->header()));
    CHECK(shown(&h.sh->sidebar()));
    // Its close (Back) brings the conversation back.
    CHECK(h.sh->mobileBack());
    pump();
    CHECK_FALSE(h.sh->threadOpen());
    CHECK(shown(&h.sh->header()));
    CHECK_FALSE(h.sh->mobileBack());
}

TEST("mobile: the desktop comes back as it was left") {
    Harness       h;
    const ConvRef design = h.conv("C0DESIGN");
    h.sh->openThread(design, h.root());
    pump();
    const float listW   = h.sh->sidebar().width();
    const float threadW = h.sh->threadPanel()->width();
    h.mobile(true, 390, 800);
    REQUIRE(h.sh->phoneView() == PhoneView::Thread);
    h.sh->mobileBack();
    h.sh->mobileBack();
    pump();
    REQUIRE(h.sh->phoneView() == PhoneView::List);
    h.sh->openThread(design, h.root());
    h.mobile(false);
    CHECK(h.sh->layout() == Layout::Desktop);
    CHECK(h.win->native().size().w == 1200);
    CHECK(shown(&h.sh->sidebar()));
    CHECK(shown(&h.sh->header()));
    CHECK(shown(h.sh->threadPanel()));
    CHECK_FALSE(h.sh->threadOverChat());
    CHECK_FALSE(shown(h.sh->header().backButton()));
    CHECK(near(h.sh->sidebar().width(), listW));
    CHECK(near(h.sh->threadPanel()->width(), threadW));
    CHECK(near(h.sh->sidebar().rowHeight(), 30));
}

TEST("mobile: the OS owns the frame: nothing fitted, the desktop's geometry is what's saved") {
    Harness h;
    h.settings.width  = 1200;
    h.settings.height = 800;
    h.mobile(true, 390, 800);
    h.sh->fitToScreen();
    h.sh->saveState();
    CHECK(h.win->native().size().w == 390);
    CHECK(h.settings.width == 1200);
    CHECK(h.settings.height == 800);
    CHECK_FALSE(h.settings.maximized);
}

TEST("mobile: the composer waits for a tap (no on-screen keyboard on every open)") {
    Harness h;
    CHECK(h.sh->composer().edit().focused()); // the desktop types at once
    h.mobile(true, 390, 800);
    h.win->setFocus(nullptr);
    h.sh->open(h.conv("C0ENG"));
    pump();
    CHECK_FALSE(h.sh->composer().edit().focused());
}

TEST("mobile: a conversation behind the phone's list isn't read") {
    Harness       h;
    const ConvRef mira = h.conv("D0MIRA");
    h.mobile(true, 390, 800);
    h.sh->open(mira);
    for (int i = 0; i < 100 && h.store.conversation(mira).unread; ++i)
        app().pump(5);
    REQUIRE(h.store.conversation(mira).unread == 0);
    // Back at the list: a new message in it stays unread.
    h.sh->mobileBack();
    h.backend.postAs(mira, h.store.conversation(mira).dmUser, "still there?");
    for (int i = 0; i < 60; ++i)
        app().pump(5);
    CHECK(h.store.conversation(mira).unread == 1);
    // Opened again: read.
    h.sh->open(mira);
    for (int i = 0; i < 100 && h.store.conversation(mira).unread; ++i)
        app().pump(5);
    CHECK(h.store.conversation(mira).unread == 0);
}
