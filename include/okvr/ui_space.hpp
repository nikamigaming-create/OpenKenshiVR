// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "background.hpp"
#include "feel.hpp"
#include "map_board.hpp"
#include "ui_hands.hpp"
#include "wrist.hpp"
#include <map>

namespace okvr {
// The game's own coordinates seen from the tracked play space. Panels stay
// where they are in the world, so locomotion and snap turns leave them behind.
struct TrackingSpace {
    Pose origin;
    float scale = 1;

    Pose toWorld(Pose local) const { return compose(origin, local, scale); }

    Pose fromWorld(Pose world) const { return relativePose(origin, world, scale); }
};

// Where things are set down: low in front of the reader, tilted like a desk,
// at the reach and height chosen in the journal.
struct Desk {
    RigOptions options;

    Pose place(Pose head, float x, float depth, float raise = 0) const;
    // On an arc around the reader, to the right for side 1 and left for -1.
    Pose beside(Pose head, float side, float separation) const;
    // Flatter than anything else, so that pieces can stand on it.
    Pose table(Pose head) const;
};

// Every panel, bracer and piece of gear around the player: which exist, where
// they stand, and what the two hands do to them.
class UiSpace {
public:
    struct Panel {
        UiSurface surface;
        uint32_t kind{}; // OkvrUiSurfaceKind, or zero for the whole menu screen
        Pose world, carriedPose;
        bool published{};      // Still offered by the game
        bool nativeView{};     // A container shown as Kenshi's own window by request
        bool carried{};        // Travels with the player instead of standing in the world
        bool pulledVisible{};  // Shown while it hangs from a hand
        bool wristPublished{}; // Was readable in the last rendered frame
        bool controlsReady = true; // Keys still correspond to the ink in the last image
        bool presented{};      // The forearm is turned over to be read
        float unfolded{};      // How far the bracer has swung out, up to one
        unsigned arm{};
        float zoom = 1;
        uint64_t owner{};
        WristState art;
        std::shared_ptr<const PackLayout> layout;
        std::shared_ptr<const PackModel> model; // Follows the layout, some frames behind
        Background<std::shared_ptr<const PackModel>> modelling;
        std::shared_ptr<const SlateLayout> sheet;

        bool is(OkvrUiSurfaceKind other) const { return kind == uint32_t(other); }

        // The pack or the other side of a trade.
        bool container() const { return is(OKVR_SURFACE_PACK) || is(OKVR_SURFACE_TRADE); }

        // A container opened as a modelled object.
        bool physical() const { return container() && !nativeView; }

        // Objects made for VR, as opposed to native windows.
        bool handheld() const {
            return is(OKVR_SURFACE_BOOK) || is(OKVR_SURFACE_SLATE) || is(OKVR_SURFACE_MAP)
                || physical();
        }

        bool custom() const { return is(OKVR_SURFACE_WRIST) || handheld(); }

        // Ornaments of a native window, placed on it.
        bool attached() const { return is(OKVR_SURFACE_ADORNMENT) || is(OKVR_SURFACE_DRAG); }
    };

    // Models are built by workers, unless their work is deferred.
    explicit UiSpace(std::launch work = std::launch::async) : work_(work) {}

    const RigOptions& options() const { return desk_.options; }
    void applyOptions(const RigOptions& rig) { desk_.options = rig; }

    std::map<uint64_t, Panel> panels;
    UiPointerResult pointer;
    WristState wrist;
    UiSurface loose;               // The item in the player's hand
    std::vector<UiSurface> pieces; // Standing on the map
    Feel felt{};                   // This frame, by one hand
    unsigned feltHand{};
    uint64_t target{};
    int pointerHand = 1;

    bool manipulating() const {
        return grabbed_ != 0 || pulledKind_ != 0 || lift_.id != 0 || board_.held;
    }

    // Interaction uses fresh aim against the last rendered wrist surface.
    // Menu descriptors and the world origin precede native publication.
    void syncInteraction(const OkvrGameState& game, const OkvrFrameInput& input) {
        sync(game, input, false);
    }

    // Rendering uses the exact publication that produced the submitted image.
    // A missing solved wrist must not fall back to a previous or raw pose.
    void syncRender(const OkvrGameState& game, const OkvrFrameInput& input) {
        sync(game, input, true);
    }

    // Turn this frame's controller samples into requests to the game.
    void input(OkvrFrameInput& input, float seconds);

private:
    std::launch work_;

    // What the game's interface offers this frame.
    struct Menu {
        bool hud{}, gear{}, slate{}, trade{}, bag{};
    };

    // Publication
    void sync(const OkvrGameState& game, const OkvrFrameInput& input, bool rendering);
    void changeWorld(const OkvrGameState& game, bool world);
    void startOver();
    void showScreen(const OkvrFrameInput& input, bool rendering);
    Menu survey(const OkvrGameState& game) const;
    void syncRoster(const OkvrGameState& game);
    void syncTrade(const OkvrGameState& game, const Menu& menu, Pose head);
    void closeUnavailable(const OkvrGameState& game, const Menu& menu);
    bool offered(
        const OkvrUiSurfaceInfo& info, const Menu& menu, const OkvrFrameInput& input) const;
    Panel& open(const OkvrGameState& game, const OkvrUiSurfaceInfo& info,
        const OkvrFrameInput& input, unsigned& windows);
    Pose openingPlace(const OkvrGameState& game, const OkvrUiSurfaceInfo& info,
        const OkvrFrameInput& input, unsigned& windows);
    Pose besideJournal(Pose head, float windowWidth);
    void seat(Panel& opening, Pose head);
    void describe(Panel& p, const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) const;
    void refreshContents(Panel& p, const OkvrGameState& game);
    void refreshPack(Panel& p, const OkvrPackState& state);
    void dress(Panel& p) const;
    void placeWrist(
        Panel& p, const OkvrGameState& game, const OkvrFrameInput& input, bool rendering) const;
    void placeSpeech(Panel& p, const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) const;
    void placeStanding(Panel& p, const OkvrUiSurfaceInfo& info, const OkvrFrameInput& input) const;
    void hangFromHand(
        Panel& p, const OkvrGameState& game, const OkvrFrameInput& input, bool rendering) const;
    void dropUnpublished();
    void placeAttached(Panel& p) const;

    // Hands
    // The key at a point of a custom panel, or zero.
    unsigned keyAt(const Panel& p, int x, int y) const;

    struct Aim {
        Pose ray;
        uint64_t panel{};
        bool hit{}, touching{};
    };

    bool handsFree() const {
        return !pointer.captured && !grabbed_ && !inspectedWrist_ && !pulledKind_;
    }

    bool pulling(const Panel& p) const { return pulledKind_ && pulledKind_ == p.kind; }

    void feel(unsigned hand, Feel what) {
        felt = what;
        feltHand = hand;
    }

    void releasePulled();
    void catchLoop(const OkvrFrameInput& input);
    void support(Panel& p, unsigned hand, Pose grip);
    void touch(const OkvrFrameInput& input, unsigned hand, Aim& aim) const;
    bool touchMap(const Panel& p, Vec3 tip, bool holding, Pose& probe) const;
    float reach(const Panel& p, Pose ray, unsigned& piece) const;
    void point(unsigned hand, Aim& aim) const;
    void swingBracers(float seconds);
    void continueInspecting();
    void inspectWrist(const Aim (&aims)[2]);
    void reachForGear(OkvrFrameInput& input, const Aim (&aims)[2]);
    void pullPack(OkvrFrameInput& input, unsigned hand);
    void pullJournal();
    void choosePointer(const OkvrFrameInput& input, const Aim (&aims)[2]);
    void adjustHeld(Panel& p, const OkvrFrameInput& input, unsigned hand, float seconds);
    void movePanels(const OkvrFrameInput& input, const Aim& aim, float seconds);
    void movePointer(
        const Panel* p, OkvrFrameInput& input, const Aim& aim, bool handoff, float seconds);
    void pressKeys(Panel& p, OkvrFrameInput& input, Pose ray);
    void pressSlate(const Panel& p, unsigned key, OkvrFrameInput& input) const;
    void pressContainer(Panel& p, unsigned key, OkvrFrameInput& input, Pose ray);
    void pressGuide(Panel& p, unsigned key, OkvrFrameInput& input);
    void forwardToGame(OkvrFrameInput& input) const;
    Pose supportedPose(Pose grip, const UiSurface& surface) const;
    void toggleJournal();
    void toggleCarried(Panel& p);
    void turnTo(unsigned page);
    void pressSquad(unsigned key, OkvrFrameInput& input);
    void askSquad(OkvrSquadAct act, const Marks& who, OkvrFrameInput& input) const;
    void carryPlate(OkvrFrameInput& input);
    void letGoOfPlate(unsigned over, OkvrFrameInput& input);
    void recall(Pose head);
    void openMap();
    void closeMap();
    void pressMap(unsigned key, OkvrFrameInput& input);
    void pickUp(unsigned piece, const OkvrHandInput& hand);
    void pickUpPerson(unsigned member);
    void carryPiece(OkvrFrameInput& input);
    void hangPiece(const UiSurface& sheet, const OkvrFrameInput& input);
    MapIntent dropIntent(const MapBoard::Held& held) const;
    void putDown(const MapBoard::Held& dropped, OkvrFrameInput& input);

    // The source item stays in Kenshi until release. Only the render mesh
    // leaves its bay. Any new publication invalidates the entire gesture.
    struct Lift {
        uint64_t id{}, revision{};
        uint64_t over{}; // The other container, when held above it
        unsigned index{}, hand{}, sourcePage{};
        float turnTime{};
        bool turned{}, direct{};
        float grabX{}, grabY{}, holdX{}, holdY{}, cell{};
        Vec3 contact;
        Quat relative;
        PackDrop drop;
    } lift_;

    void beginLift(const Panel& p, const OkvrHandInput& hand, Pose ray);
    void updateLift(OkvrFrameInput& input, const Aim& aim, float seconds);
    const Panel* liftSource(const OkvrFrameInput& input) const;
    bool carryAcross(const Panel& from, uint64_t aimed, OkvrFrameInput& input);
    bool dwellOnFlap(const Panel& p, float seconds);
    void aimDrop(const Panel& p, Pose ray);
    void renderContainer(Panel& p, const OkvrGameState& game, const OkvrFrameInput& input);
    Lot offeredLot() const;
    void renderLifted(Panel& p, const OkvrGameState& game, const OkvrFrameInput& input);

    TrackingSpace space_;
    Desk desk_;
    HandSignals signals_;
    HandContacts contacts_;
    UiPointer router_;
    bool inWorld_{}, trading_{}, weaponDrawn_{};
    uint64_t character_{};
    static constexpr unsigned arrivalUpdates = 180;
    unsigned arriving_{}; // Updates left until the view rests in a new body
    OkvrObjectKey wristOwner_{};
    SquadView company_;
    MapBoard board_;
    std::shared_ptr<const TradeNote> trade_;

    // Pages, and what stands open
    bool hudOpen_{}, bookOpen_{}, mapOpen_{};
    unsigned bookPage_ = SquadPage;
    unsigned packPage_{}, stockPage_{};

    unsigned& pageOf(const Panel& p) { return p.is(OKVR_SURFACE_TRADE) ? stockPage_ : packPage_; }

    // One of these at a time: a native window moved by its ray, a bracer held
    // up for the other hand, or gear pulled out by its strap or edge.
    uint64_t grabbed_{}, inspectedWrist_{};
    uint32_t pulledKind_{};
    unsigned pulledHand_{};
    Pose grabOffset_;
    uint64_t supported_{}; // Pulled gear which was caught where it stood
    Pose supportOffset_;

    uint64_t touched_{}; // Container under the pointing fingertips
    unsigned pressedKey_{};
    bool wasCustom_{};
    uint64_t serial_ = 1000000, group_ = 1000000;
};
} // namespace okvr
