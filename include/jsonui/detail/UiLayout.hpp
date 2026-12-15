#pragma once
#include "jsonui/animation.hpp"
#include "jsonui/assets.hpp"
#include "jsonui/detail/FontKind.hpp"
#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiTextureMeta.hpp"
#include "jsonui/value.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace jsonui::engine {
struct FactoryItem {
    std::string id;
    Vars vars;
    std::string collection;
    int index = -1;
    std::string identity;
    double age = 0;
    // Applied to descendants of the generated control before bindings are evaluated.
    Vars properties;
    // Overrides the generated control's name when nonempty.
    std::string name;
};

class UiData {
  public:
    virtual ~UiData() = default;
    virtual bool Global(const std::string& name, json::Value& out) const = 0;

    virtual int CollectionSize(const std::string& collection) const {
        return 0;
    }

    virtual std::string CollectionIdentity(const std::string&, int) const {
        return {};
    }

    virtual bool CollectionValue(const std::string& collection, int index, const std::string& binding,
                                 json::Value& out) const {
        return false;
    }

    virtual std::vector<FactoryItem> Factory(const std::string& name) const {
        return {};
    }
};

struct AnchoredOffset {
    std::array<float, 2> fractions{};
    bool relative = true;
};

struct AnimHost {
    struct Rec {
        struct SheetState {
            struct TextureExtent {
                std::string texture;
                std::string provider;
                std::array<int, 2> physical{};
                std::array<float, 2> authored{};
                bool operator==(const TextureExtent&) const = default;
            };

            std::optional<double> resetAt;
            std::optional<double> lastUpdate;
            std::optional<TextureExtent> extent;
            std::optional<double> extentPresentedAt;
            float elapsed = 0;
            int frame = 0;
            bool descending = false;
        };

        double start = 0;
        uint64_t seen = 0;
        bool finished = false;
        std::string destroyName, transitionEvent;
        double lastTick = 0, activation = 0, transitionUntil = 0;
        double stepStart = 0, stepDuration = 0;
        std::string ownerKey;
        size_t step = 0;
        std::vector<SheetState> sheets;
        bool started = false;
        bool needsPresentation = false;
        std::optional<double> presentedAt;
        uint64_t playSerial = 0, resetSerial = 0, headPlaySerial = 0;
        std::string definitionSignature;
        std::unordered_map<std::string, json::Value> written;
        json::Value stepFrom, stepTo;

        bool WaitingForSheetExtent() const {
            return step < sheets.size() && sheets[step].extent && !sheets[step].extentPresentedAt;
        }
    };

    double now = 0;

    struct UpdateInterval {
        double begin;
        double end;
    };

    std::vector<UpdateInterval> pendingUpdates;
    bool explicitUpdates = false;
    uint64_t epoch = 0;
    bool animating = false;
    std::unordered_map<std::string, Rec> recs;

    struct BindingRec {
        json::Value value;
        std::string ownerKey;
        uint64_t seen = 0;
        bool hasValue = false, visible = false, previousVisible = false;
        bool readOnce = false;
        bool delivered = false;
    };

    std::unordered_map<std::string, BindingRec> bindingRecs;
    std::unordered_map<std::string, AnchoredOffset> anchoredOffsets;
    std::unordered_map<std::string, std::array<float, 4>> imageSlices;
    std::unordered_set<std::string> liveInstances;
    std::unordered_set<std::string> evaluatedAnimationOwners;
    std::unordered_map<std::string, double> events;
    std::unordered_map<std::string, uint64_t> eventSerials;
    uint64_t nextEventSerial = 0;
    std::unordered_set<std::string> observedEvents;
    bool replayNeeded = false;
    animation_notifications notifications;
    std::string rootKey;
    std::unordered_set<std::string> destroyed;
    std::unordered_set<std::string> destroyedSeen;

    double TransitionRemaining(const std::string& event) const {
        const auto serial = eventSerials.find(event);
        if (serial == eventSerials.end())
            return 0;
        if (event == "screen.exit_pop") {
            const auto end = eventSerials.find("screen.exit_end");
            if (end != eventSerials.end() && end->second > serial->second)
                return 0;
        }
        double remaining = 0;
        for (const auto& [key, rec] : recs)
            if (rec.transitionEvent == event && rec.playSerial == serial->second && rec.started &&
                !rec.finished && rec.seen == epoch)
                remaining = std::max(remaining, rec.transitionUntil - now);
        return remaining;
    }

    bool TransitionActive(const std::string& event) const {
        return TransitionRemaining(event) > 0;
    }

    void FireAt(const std::string& name, double time) {
        if (name.empty())
            return;

        const auto existing = events.find(name);
        if (existing != events.end() && existing->second > time)
            return;
        events[name] = time;
        eventSerials[name] = ++nextEventSerial;
        replayNeeded |= observedEvents.contains(name);
        animating = true;
    }

    void Fire(const std::string& name) {
        FireAt(name, now);
    }

    void Notify(animation_event event) {
        if (event.name.empty())
            return;
        FireAt(event.name, event.time);
        constexpr std::size_t maxPending = 4096;
        if (notifications.events.size() < maxPending)
            notifications.events.push_back(std::move(event));
        else
            ++notifications.dropped;
    }
};

struct ScrollStatus {
    bool atEnd = true;
    bool hitBottom = false;
    std::optional<bool> barVisible;
    bool operator==(const ScrollStatus&) const = default;
};

struct ScrollState {
    struct ThumbFade {
        std::optional<int> pointer;
        float alpha = 1.f;
        bool hasArtwork = false;

        bool active() const {
            return hasArtwork && !pointer && alpha > 0.f;
        }
    };

    ScrollStatus status;
    std::optional<float> offset;
    std::optional<ThumbFade> thumbFade;
    float range = 0;
    float positionedOffset = 0;
    bool forceRequested = false;
    bool bottomRequested = false;
    bool elastic = false;
};

struct UiServices {
    bool hostWidgetPresentation = false;
    float scrollOffset = 0;
    const std::unordered_map<std::string, float>* scrollOffsets = nullptr;

    std::function<const Vars*(std::string_view)> controlProperties;

    std::function<const Vars*(std::string_view)> controlOverrides;
    std::function<FontKind(FontKind)> resolveFont;
    std::function<std::optional<float>(std::string_view, std::string_view)> alphaOverride;
    const std::unordered_map<std::string, int>* radioSelection = nullptr;
    std::function<std::shared_ptr<Node>(DeferredFactory&)> factoryTemplate;
    std::function<json::Value(const std::string& ref, const std::string& ns)> animDef;
    AnimHost* anim = nullptr;
    std::function<float(const std::string& text, float scale, FontKind font)> textWidth;
    std::function<float(float scale, FontKind font)> lineHeight;
    std::function<bool(const std::string& texture, int& width, int& height)> textureSize;
    std::function<bool(const std::string& texture, int& width, int& height)> textureBaseSize;
    std::function<std::shared_ptr<const AsepriteAnimation>(const std::string& texture)> textureAnimation;
    std::function<std::string(const std::string& key)> localize;
    std::function<std::shared_ptr<Node>(DeferredFactory&, const Vars&)> specializedFactoryTemplate;
    const std::unordered_map<std::string, std::size_t>* cyclerPages = nullptr;
    const std::unordered_map<std::string, int>* wheelSelections = nullptr;
    const std::unordered_map<std::string, ScrollState>* scrollStates = nullptr;
    const std::unordered_map<std::string, ScrollStatus>* scrollStatus = nullptr;
    std::function<std::optional<texture_asset>(std::string_view texture, std::string_view fileSystem)>
        textureAsset;
};

struct LNode {
    const Node* src = nullptr;
    std::shared_ptr<const Node> ownedSource;
    std::string type;
    std::string id;
    bool visible = true, enabled = true;
    bool paint = true;

    bool layoutAnimationPending = false;
    std::string instanceKey;
    double initialAnimationAge = 0;
    json::Value bag = json::Value::MakeObject();
    std::shared_ptr<const json::Value> childBag;
    std::shared_ptr<const Vars> descendantCreationProperties;

    std::vector<std::string> defaultKeys;
    std::vector<std::string> gatedBindingTargets;
    json::Value p = json::Value::MakeObject();
    std::optional<AnchoredOffset> anchoredOffset;
    std::optional<std::array<float, 4>> nineSliceOverride;
    float x = 0, y = 0, w = 0, h = 0;
    float ax = 0, ay = 0;

    float scrollTrackTop = 0, scrollTrackHeight = 0, scrollMax = 0;
    float scrollTrackX = 0, scrollTrackWidth = 0;
    float scrollViewportLength = 0;
    float scrollOffset = 0, scrollRange = 0;
    bool scrollContent = false, scrollHorizontal = false;
    bool scrollGesture = false, scrollGestureMotion = false;
    const LNode* wheelViewport = nullptr;
    const LNode* wheelTrack = nullptr;
    std::optional<bool> touchScrollbar;
    std::optional<bool> scrollbarFits;
    std::optional<ScrollState> scrollState;
    float sliderStart = 0, sliderEnd = 0;
    std::array<float, 4> sliderThumb{};
    bool sliderVertical = false;
    std::optional<float> sliderProgressRatio;
    int layer = 0;
    float alpha = 1.0f;
    float localAlpha = 1.0f;
    float descendantAlpha = 1.0f;
    bool propagateAlpha = false;
    std::string collection;
    int index = -1;
    int rawChatIndex = -1;
    std::string text;
    FontKind font = FontKind::Bitmap;
    std::vector<std::unique_ptr<LNode>> kids;

    bool measured = false;
    std::array<float, 9> measureInputs{};
    bool dependsW = false, dependsH = false;
    bool fromFactory = false;
    bool needSibW = false, needSibH = false;
    bool leadingSibW = false, leadingSibH = false;
    bool pendingW = false, pendingH = false;
    bool splitLongWords = false;
    bool editableText = false;
    int textLines = 1;
    float textWidth = 0;
    std::vector<std::string> lines;
    std::size_t cyclePage = 0, cyclePages = 0;
    int pageIndicatorSlot = -1;
    int wheelSlice = -1;
    std::vector<std::string> wheelStates;

    bool IsLabel() const {
        return type == "label" || type == "label_cycler";
    }

    bool IsImage() const {
        return type == "image" || type == "image_cycler";
    }

    bool IsGrid() const {
        return type == "grid" || type == "grid_page_indicator";
    }

    void ApplyAlpha(float inherited) {
        alpha = inherited * localAlpha;
        descendantAlpha = inherited * (propagateAlpha ? localAlpha : 1.f);
    }

    std::string Str(const char* key, const std::string& fallback = {}) const {
        const json::Value* v = p.Find(key);
        return v && v->IsString() ? v->string : fallback;
    }

    double Num(const char* key, double fallback) const {
        const json::Value* v = p.Find(key);
        return v && v->IsNumber() ? v->number : fallback;
    }

    bool Bool(const char* key, bool fallback) const {
        const json::Value* v = p.Find(key);
        if (!v)
            return fallback;
        if (v->IsBool())
            return v->boolean;
        if (v->IsNumber())
            return v->number != 0;
        return fallback;
    }

    const json::Value* Get(const char* key) const {
        return p.Find(key);
    }
};

std::unique_ptr<LNode> EvaluateTree(const Node& root, const UiData& data, const UiServices& services,
                                    float guiW, float guiH,
                                    std::unordered_set<std::string>* controlDiagnostics = nullptr);
}
