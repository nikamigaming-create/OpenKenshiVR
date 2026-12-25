// SPDX-License-Identifier: GPL-3.0-or-later
// Each native window keeps its own draw scope and native widget hit testing.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <map>
#include <string>
#include <algorithm>
#include <cstring>
#include <mygui/MyGUI_Gui.h>
#include <mygui/MyGUI_LayerManager.h>
#include <mygui/MyGUI_LayerNode.h>
#include <mygui/MyGUI_RenderManager.h>
#include <mygui/MyGUI_IRenderTarget.h>
#include <mygui/MyGUI_EditBox.h>
#include <ogre/OgreVector3.h>
#include <kenshi/Dialogue.h>
#include "ui_surfaces.hpp"
#include "hook.hpp"
#include "lock.hpp"

namespace okvr_game {
namespace {
// Stands for the HUD surface until every window has been seen.
const uint64_t OWNED_BY_HUD = UINT64_MAX;

struct Record {
    MyGUI::ILayerNode* node;
    std::string originalLayer, name;
    OkvrUiSurfaceInfo info;
    unsigned lastUpdate; // The update that last found this window alive.
    bool visible, moved, wristAdornment;

    Record() : node(0), lastUpdate(0), visible(false), moved(false), wristAdornment(false) {
        memset(&info, 0, sizeof(info));
    }
};

typedef std::map<MyGUI::Widget*, Record> Records;
typedef std::map<MyGUI::ILayerNode*, uint64_t> NodeIds;

// Native windows by their root widget.
Records records;
std::map<MyGUI::Widget*, Ogre::Vector3> speech;
uint64_t nextId = 1;
unsigned updates = 0;
bool suspended = false;
bool reattaching = false;

// Read while rendering.
SRWLOCK nodeLock = SRWLOCK_INIT;
NodeIds nodes;
SRWLOCK snapshotLock = SRWLOCK_INIT;
OkvrUiSurfaceInfo snapshot[OKVR_MAX_UI_SURFACES];
unsigned snapshotCount = 0;
volatile LONG viewWidth = 0, viewHeight = 0;

void (*scope)(uint64_t) = 0;
__declspec(thread) uint64_t drawing = 0;
__declspec(thread) MyGUI::Widget* selected = 0;
void (*renderOriginal)(MyGUI::LayerNode*, MyGUI::IRenderTarget*, bool) = 0;
MyGUI::Widget* (*pickOriginal)(MyGUI::LayerManager*, int, int) = 0;
void (*unlinkOriginal)(MyGUI::LayerManager*, MyGUI::Widget*) = 0;

struct ReattachGuard {
    bool previous;

    ReattachGuard() : previous(reattaching) { reattaching = true; }

    ~ReattachGuard() { reattaching = previous; }
};

struct DrawScope {
    uint64_t previous;

    explicit DrawScope(MyGUI::ILayerNode* node) : previous(drawing) {
        {
            SharedLock lock(nodeLock);
            const NodeIds::const_iterator found = nodes.find(node);
            if (found != nodes.end())
                drawing = found->second;
        }
        if (scope)
            scope(drawing);
    }

    ~DrawScope() {
        drawing = previous;
        if (scope)
            scope(previous);
    }
};

void render(MyGUI::LayerNode* self, MyGUI::IRenderTarget* target, bool update) {
    DrawScope drawScope(self);
    renderOriginal(self, target, update);
}

MyGUI::ILayerItem* itemAt(MyGUI::Widget* root, int x, int y) {
    return static_cast<MyGUI::ILayerItem*>(root)->getLayerItemByPoint(x, y);
}

bool isHud(MyGUI::Widget* root) {
    const Records::const_iterator found = records.find(root);
    return found != records.end() && found->second.info.kind == OKVR_SURFACE_HUD;
}

MyGUI::Widget* pick(MyGUI::LayerManager* self, int x, int y) {
    if (!selected)
        return pickOriginal(self, x, y);
    // Buttons drawn with the HUD are native windows of their own.
    if (isHud(selected))
        for (Records::const_iterator i = records.begin(); i != records.end(); ++i)
            if (i->second.wristAdornment && i->second.visible && i->first->getVisible())
                if (MyGUI::ILayerItem* button = itemAt(i->first, x, y))
                    return dynamic_cast<MyGUI::Widget*>(button);
    MyGUI::ILayerItem* hit = itemAt(selected, x, y);
    return hit ? dynamic_cast<MyGUI::Widget*>(hit) : 0;
}

void unlink(MyGUI::LayerManager* self, MyGUI::Widget* widget) {
    if (!reattaching) {
        const Records::iterator found = records.find(widget);
        if (found != records.end()) {
            {
                ExclusiveLock lock(nodeLock);
                nodes.erase(found->second.node);
            }
            records.erase(found);
        }
        speech.erase(widget);
    }
    if (selected == widget)
        selected = 0;
    unlinkOriginal(self, widget);
}

// The game projects speech through its one flat camera. Keep the place in the
// world it was meant for and lay the text out where it is never clipped.
void (*speechOriginal)(DialogueSpeechBubble*, const Ogre::Vector3&) = 0;

void speechPosition(DialogueSpeechBubble* self, const Ogre::Vector3& position) {
    speechOriginal(self, position);
    if (suspended || !self || !self->textBox)
        return;
    MyGUI::Widget* root = self->textBox;
    while (root->getParent())
        root = root->getParent();
    speech[root] = position;
    self->setPosition(viewWidth / 2, viewHeight / 2);
}

// Kenshi lays its windows out for a wide screen and picks font sizes from the
// view. A headset eye is nearly square, which would stretch every window. Give
// the GUI a wide view of its own; each window is captured and shown apart.
void (*resizeOriginal)(MyGUI::RenderManager*, const MyGUI::IntSize&) = 0;

void resizeView(MyGUI::RenderManager* self, const MyGUI::IntSize& size) {
    const int native = size.height, height = size.width * 9 / 16;
    if (size.width >= 640 && size.height > height + height / 8) {
        MyGUI::IRenderTarget* target = dynamic_cast<MyGUI::IRenderTarget*>(self);
        if (target && &size == &self->getViewSize()) {
            const_cast<MyGUI::IntSize&>(size).height = height;
            MyGUI::RenderTargetInfo& info = const_cast<MyGUI::RenderTargetInfo&>(target->getInfo());
            info.pixScaleX = 1.f / size.width;
            info.pixScaleY = 1.f / height;
            info.aspectCoef = float(height) / size.width;
        }
        noteFormat("Native GUI layout: %dx%d inside a %dx%d eye%s", size.width, size.height,
            size.width, native, size.height == height ? "" : " (unchanged; view not writable)");
    }
    InterlockedExchange(&viewWidth, size.width);
    InterlockedExchange(&viewHeight, size.height);
    resizeOriginal(self, size);
}

bool endsWith(const std::string& text, const char* suffix) {
    const size_t size = strlen(suffix);
    return text.size() >= size && text.compare(text.size() - size, size, suffix) == 0;
}

MyGUI::Widget* namedChild(MyGUI::Widget* root, const char* suffix) {
    MyGUI::EnumeratorWidgetPtr child = root->getEnumerator();
    while (child.next())
        if (endsWith(child.current()->getName(), suffix))
            return child.current();
    return 0;
}

bool covers(const MyGUI::IntCoord& rect, const MyGUI::IntSize& view) {
    return rect.left <= 0 && rect.top <= 0 && rect.width >= view.width
        && rect.height >= view.height;
}

// The smallest rectangle around the visible widgets given to it.
class VisibleBounds {
    MyGUI::IntCoord rect_;
    bool empty_;

public:
    VisibleBounds() : empty_(true) {}

    void add(MyGUI::Widget* widget) {
        if (!widget || !widget->getVisible())
            return;
        const MyGUI::IntCoord child = widget->getAbsoluteCoord();
        if (child.width <= 0 || child.height <= 0)
            return;
        if (empty_) {
            rect_ = child;
            empty_ = false;
            return;
        }
        const int right = std::max(rect_.left + rect_.width, child.left + child.width),
                  bottom = std::max(rect_.top + rect_.height, child.top + child.height);
        rect_.left = std::min(rect_.left, child.left);
        rect_.top = std::min(rect_.top, child.top);
        rect_.width = right - rect_.left;
        rect_.height = bottom - rect_.top;
    }

    bool empty() const { return empty_; }

    const MyGUI::IntCoord& rect() const { return rect_; }
};

VisibleBounds tutorialBounds(MyGUI::Widget* tutorial, MyGUI::Widget* hints) {
    VisibleBounds bounds;
    bounds.add(tutorial);
    if (hints->getVisible()) {
        MyGUI::EnumeratorWidgetPtr children = hints->getEnumerator();
        while (children.next())
            bounds.add(children.current());
    }
    return bounds;
}

VisibleBounds contentBounds(MyGUI::Widget* root, const MyGUI::IntSize& view) {
    VisibleBounds bounds;
    MyGUI::EnumeratorWidgetPtr children = root->getEnumerator();
    while (children.next())
        if (children.current() && !covers(children.current()->getAbsoluteCoord(), view))
            bounds.add(children.current());
    return bounds;
}

// The HUD's own strip at the foot of the view.
MyGUI::IntCoord hudStrip(MyGUI::Widget* root, const MyGUI::IntSize& view) {
    int top = view.height;
    MyGUI::EnumeratorWidgetPtr children = root->getEnumerator();
    while (children.next())
        if (children.current()->getVisible()) {
            const MyGUI::IntCoord child = children.current()->getAbsoluteCoord();
            if (child.top >= view.height * 3 / 5 && child.width > 0 && child.height > 0)
                top = std::min(top, child.top);
        }
    return MyGUI::IntCoord(0, top, view.width, view.height - top);
}

void copyRect(OkvrUiSurfaceInfo& info, const MyGUI::IntCoord& rect, const MyGUI::IntSize& view) {
    info.x = std::max(0, rect.left);
    info.y = std::max(0, rect.top);
    info.width = std::max(0, std::min(view.width, rect.left + rect.width) - info.x);
    info.height = std::max(0, std::min(view.height, rect.top + rect.height) - info.y);
}

bool isWindowLayer(const std::string& layer) {
    static const char* const names[] = {
        "Window", "Popup", "Modal", "Overlapped", "MiddleFront", "Dialog", "Info"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (layer == names[i])
            return true;
    return false;
}

// What a native top-level window is, judged by its layer, name and children.
struct WindowLook {
    enum Presence {
        SHOWN,
        EMPTY,  // Nothing of it is on screen.
        IGNORED // Not a window to capture.
    };

    std::string layer;
    MyGUI::IntCoord rect;
    bool hud, dragImage, hudButton, panel;

    bool adornment() const { return layer == "ToolTip" || dragImage || hudButton; }

    bool needsOwnNode() const {
        return hud || panel || layer == "ToolTip" || layer == "DragAndDrop";
    }

    Presence read(MyGUI::Widget* root, const Record* known, const MyGUI::IntSize& view) {
        if (!root->getVisible())
            return EMPTY;
        if (!root->getLayer())
            return IGNORED;
        layer = known && known->moved ? known->originalLayer : root->getLayer()->getName();
        rect = root->getAbsoluteCoord();
        hud = namedChild(root, "ShortcutsPanel") != 0;
        dragImage = isDragImage(root);
        hudButton = isHudButton(root);
        // This native layout has a permanently visible, empty viewport root.
        // Only its actual tutorial window and populated hints form a surface.
        MyGUI::Widget* tutorial = namedChild(root, "TutorialWindow");
        MyGUI::Widget* hints = namedChild(root, "TooltipsPanel");
        const bool isTutorial = tutorial && hints;
        if (isTutorial && !fitTo(tutorialBounds(tutorial, hints)))
            return EMPTY;
        panel = !hud && !isTutorial && isPanel(root, view);
        if (panel && !fitTo(contentBounds(root, view)))
            return EMPTY;
        return adornment() || hud || panel || isWindowLayer(layer) ? SHOWN : IGNORED;
    }

private:
    // The owned InventoryItem layout uses Info, with an ItemImage child.
    // Info also holds actual message windows, which retain independent poses.
    bool isDragImage(MyGUI::Widget* root) const {
        return layer == "DragAndDrop" || (layer == "Info" && namedChild(root, "ItemImage"));
    }

    bool isHudButton(MyGUI::Widget* root) const {
        return layer == "MiddleFront" && root->getTypeName() == "Button"
            && endsWith(root->getName(), "ExtendedStatsButton");
    }

    bool isPanel(MyGUI::Widget* root, const MyGUI::IntSize& view) const {
        return covers(rect, view) && (layer == "Middle" || layer == "Main")
            && !endsWith(root->getName(), "tips");
    }

    bool fitTo(const VisibleBounds& bounds) {
        if (!bounds.empty())
            rect = bounds.rect();
        return !bounds.empty();
    }
};

// A window that opens, or whose widget the game used again, is a new surface.
void openSurface(Record& record, MyGUI::Widget* root, const WindowLook& look) {
    record.info.id = nextId++;
    record.name = root->getName();
    noteFormat("UI surface %llu opened: %s type=%s layer=%s rect=%d,%d,%d,%d adornment=%u",
        record.info.id, record.name.c_str(), root->getTypeName().c_str(), look.layer.c_str(),
        look.rect.left, look.rect.top, look.rect.width, look.rect.height,
        unsigned(look.adornment()));
}

unsigned surfaceKind(const WindowLook& look, MyGUI::Widget* root, const UiSurfaceRoles& roles) {
    if (speech.count(root))
        return OKVR_SURFACE_SPEECH;
    if (roles.replaced.contains(root))
        return OKVR_SURFACE_REPLACED;
    if (look.hud)
        return OKVR_SURFACE_HUD;
    if (look.dragImage)
        return OKVR_SURFACE_DRAG;
    if (look.adornment())
        return OKVR_SURFACE_ADORNMENT;
    if (root == roles.pack)
        return OKVR_SURFACE_PACK;
    if (root == roles.bag)
        return OKVR_SURFACE_BAG;
    return root == roles.trade ? OKVR_SURFACE_TRADE : OKVR_SURFACE_WINDOW;
}

// Windows on a shared layer node can only be captured together, so move them
// to a layer that gives each its own.
void giveOwnNode(Record& record, MyGUI::Widget* root, const WindowLook& look) {
    MyGUI::LayerManager& layers = MyGUI::LayerManager::getInstance();
    if (record.moved || !look.needsOwnNode() || !layers.isExist("Window"))
        return;
    record.originalLayer = look.layer;
    ReattachGuard guard;
    layers.attachToLayerNode("Window", root);
    record.moved = true;
}

void describeSurface(Record& record, MyGUI::Widget* root, const WindowLook& look,
    const UiSurfaceRoles& roles, uint64_t pointerTarget, const MyGUI::IntSize& view) {
    if (!record.visible || record.name != root->getName())
        openSurface(record, root, look);
    record.visible = true;
    record.wristAdornment = look.hudButton;
    record.info.kind = surfaceKind(look, root, roles);
    if (record.info.kind == OKVR_SURFACE_SPEECH) {
        const Ogre::Vector3& speaker = speech.find(root)->second;
        record.info.anchor[0] = speaker.x;
        record.info.anchor[1] = speaker.y;
        record.info.anchor[2] = speaker.z;
    }
    record.info.ownerId = look.hudButton ? OWNED_BY_HUD : look.adornment() ? pointerTarget : 0;
    giveOwnNode(record, root, look);
    record.node = root->getLayerNode();
    copyRect(record.info, look.hud ? hudStrip(root, view) : look.rect, view);
    strncpy_s(record.info.name, record.name.c_str(), _TRUNCATE);
}

// The surfaces found by one update, and the layer nodes they are drawn from.
struct SurfaceList {
    OkvrUiSurfaceInfo surfaces[OKVR_MAX_UI_SURFACES];
    unsigned count;
    NodeIds nodeIds;

    SurfaceList() : count(0) {}

    void add(const Record& record) {
        if (!record.node || record.info.width <= 0 || record.info.height <= 0
            || count == OKVR_MAX_UI_SURFACES)
            return;
        nodeIds[record.node] = record.info.id;
        surfaces[count++] = record.info;
    }

    void resolveHudOwner() {
        uint64_t hud = 0;
        for (unsigned i = 0; i < count; ++i)
            if (surfaces[i].kind == OKVR_SURFACE_HUD)
                hud = surfaces[i].id;
        for (unsigned i = 0; i < count; ++i)
            if (surfaces[i].ownerId == OWNED_BY_HUD)
                surfaces[i].ownerId = hud;
    }

    void publish() {
        {
            ExclusiveLock lock(nodeLock);
            nodes.swap(nodeIds);
        }
        ExclusiveLock lock(snapshotLock);
        snapshotCount = count;
        memcpy(snapshot, surfaces, count * sizeof(surfaces[0]));
    }
};

void forgetClosedWindows() {
    for (Records::iterator i = records.begin(); i != records.end();)
        if (i->second.lastUpdate != updates)
            records.erase(i++);
        else
            ++i;
}
} // namespace

bool initializeUiSurfaces(void (*drawScope)(uint64_t)) {
    scope = drawScope;
    HMODULE module = GetModuleHandleW(L"MyGUIEngine_x64.dll");
    if (!hookExport(module, "?renderToTarget@LayerNode@MyGUI@@UEAAXPEAVIRenderTarget@2@_N@Z",
            render, &renderOriginal)
        || !hookExport(module, "?getWidgetFromPoint@LayerManager@MyGUI@@QEAAPEAVWidget@2@HH@Z",
            pick, &pickOriginal)
        || !hookExport(module, "?_unlinkWidget@LayerManager@MyGUI@@EEAAXPEAVWidget@2@@Z", unlink,
            &unlinkOriginal)
        || !hookExport(module, "?onResizeView@RenderManager@MyGUI@@MEAAXAEBU?$TSize@H@types@2@@Z",
            resizeView, &resizeOriginal))
        return false;
    void (DialogueSpeechBubble::*place)(const Ogre::Vector3&) = &DialogueSpeechBubble::setPosition;
    if (!hookOnce(KenshiLib::GetRealAddress(place), speechPosition, &speechOriginal))
        note("Speech stays in the flat layout; its placement hook is unavailable");
    return true;
}

void restoreUiSurfaces() {
    if (MyGUI::LayerManager* layers = MyGUI::LayerManager::getInstancePtr()) {
        ReattachGuard guard;
        for (Records::const_iterator i = records.begin(); i != records.end(); ++i)
            if (i->second.moved && layers->isExist(i->second.originalLayer))
                layers->attachToLayerNode(i->second.originalLayer, i->first);
    }
    speech.clear();
    records.clear();
    selected = 0;
    {
        ExclusiveLock lock(nodeLock);
        nodes.clear();
    }
    ExclusiveLock lock(snapshotLock);
    snapshotCount = 0;
}

void suspendUiSurfaces() {
    if (!suspended)
        restoreUiSurfaces();
    suspended = true;
}

void updateUiSurfaces(const UiSurfaceRoles& roles, uint64_t pointerTarget) {
    suspended = false;
    MyGUI::Gui* gui = MyGUI::Gui::getInstancePtr();
    MyGUI::RenderManager* render = MyGUI::RenderManager::getInstancePtr();
    if (!gui || !render || !MyGUI::LayerManager::getInstancePtr())
        return;
    const MyGUI::IntSize view = render->getViewSize();
    SurfaceList found;
    ++updates;
    MyGUI::EnumeratorWidgetPtr roots = gui->getEnumerator();
    while (roots.next()) {
        MyGUI::Widget* root = roots.current();
        if (!root)
            continue;
        const Records::iterator known = records.find(root);
        Record* record = known != records.end() ? &known->second : 0;
        if (record)
            record->lastUpdate = updates;
        WindowLook look;
        const WindowLook::Presence presence = look.read(root, record, view);
        if (presence == WindowLook::EMPTY && record)
            record->visible = false;
        if (presence != WindowLook::SHOWN)
            continue;
        if (!record) {
            record = &records[root];
            record->lastUpdate = updates;
        }
        describeSurface(*record, root, look, roles, pointerTarget, view);
        found.add(*record);
    }
    forgetClosedWindows();
    found.resolveHudOwner();
    found.publish();
}

void readUiSurfaces(OkvrGameState& output) {
    output.uiWidth = unsigned(InterlockedCompareExchange(&viewWidth, 0, 0));
    output.uiHeight = unsigned(InterlockedCompareExchange(&viewHeight, 0, 0));
    SharedLock lock(snapshotLock);
    output.uiSurfaceCount = snapshotCount;
    memcpy(output.uiSurfaces, snapshot, snapshotCount * sizeof(snapshot[0]));
}

bool matchesUiSurface(uint64_t id, MyGUI::Widget* root) {
    const Records::const_iterator found = id ? records.find(root) : records.end();
    return found != records.end() && found->second.visible && found->second.info.id == id
        && root->getVisible();
}

bool selectUiSurface(uint64_t id) {
    selected = 0;
    if (!id)
        return true;
    for (Records::const_iterator i = records.begin(); i != records.end(); ++i)
        if (i->second.info.id == id && i->second.visible && i->first->getVisible()) {
            selected = i->first;
            return true;
        }
    return false;
}

void clearUiSurfaceSelection() {
    selected = 0;
}
} // namespace okvr_game
