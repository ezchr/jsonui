#pragma once
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/layout/Dimensions.hpp"
#include <span>
#include <unordered_map>

namespace jsonui::engine::layout {
struct Collection {
    std::string name;
    int index;
    std::string identity{};
    double age = 0;
};

class Evaluator {
  public:
    Evaluator(const UiData& data, const UiServices& services,
              std::unordered_set<std::string>* controlDiagnostics = nullptr);

    std::unique_ptr<LNode>
    Instantiate(const Node& node, const std::vector<Collection>& outerCollections, const Vars* factoryVars,
                int parentLayer, float inheritedAlpha, bool parentEnabled = true, bool parentVisible = true,
                const char* runtimeName = nullptr, bool artwork = false, std::string_view generatedScope = {},
                const LNode* propertyBagOwner = nullptr, const Vars* creationProperties = nullptr);

    void Measure(LNode& n, float pw, float ph, float fillW, float fillH, float sibW, float sibH,
                 bool viewport = false, float inheritedW = kUnknown, float inheritedH = kUnknown);

    void Place(LNode& n, float ax, float ay);

    void ResolvePageIndicators(LNode& n);

    void LayoutTooltips(LNode& root, float width, float height);

    void ResolveScrollbarVisibility(LNode& root, float width, float height);

    void FitScrollbars(LNode& n, bool provisional = false);

    void FitSliders(LNode& n);

  private:
    void ResolveWheelStates(LNode& wheel, const Vars* vars) const;
    size_t instantiated = 0;
    bool hasTooltips = false;
    const UiData& data;
    const UiServices& services;
    std::unordered_set<std::string>* controlDiagnostics;
    std::unordered_map<std::string, std::pair<int, int>> imageSizes;
    std::unordered_map<std::string, int> radioIndices;
    std::unordered_map<const Node*, std::vector<std::size_t>> childOrders;
    std::unordered_map<const Node*, std::vector<std::size_t>> propertyOrders;
    std::vector<std::shared_ptr<Node>> factoryVariants;

    struct NameScope {
        NameScope* parent = nullptr;
        const LNode* owner = nullptr;
        std::span<const LNode* const> pendingChildren{};
        std::size_t childIndex = 0;
    };

    struct ScopeGuard {
        NameScope*& current;
        NameScope* previous;

        ScopeGuard(NameScope*& current, NameScope& next) : current(current), previous(current) {
            current = &next;
        }

        ~ScopeGuard() {
            current = previous;
        }
    };

    NameScope* activeScope = nullptr;
    Collection Row(const std::string& name, int index) const;

    struct GridBuildContext {
        std::vector<Collection> collections;
        Vars variables;
        std::string generatedScope;
        bool parentVisible = false;
    };

    struct FittedGrid {
        GridBuildContext build;
        std::vector<const LNode*> ancestors;
        std::size_t first = 0, count = 0;
        int limit = 0;
    };

    std::unordered_map<const LNode*, FittedGrid> fittedGrids;
    std::unordered_map<const LNode*, GridBuildContext> pageIndicators;

    struct SiblingFactoryOutput {
        std::vector<std::unique_ptr<LNode>> children;
        int maximum = 0;
        bool front = false;
    };

    std::unordered_map<const LNode*, SiblingFactoryOutput> siblingFactoryOutputs;

    std::unique_ptr<LNode> InstantiateGridItem(LNode& grid, const std::vector<Collection>& collections,
                                               const Vars* vars, bool parentVisible, std::string_view scope,
                                               int index);
    void FitGridChildren(LNode& grid, FittedGrid& fit, float width, float height);
    void ForgetSubtree(const LNode& child);
    void ArrangeFactoryChildren(LNode& owner, std::size_t generated, int maximum, bool front);
    void AttachSiblingFactoryOutputs(LNode& owner);
    mutable std::vector<std::pair<const LNode*, std::string>> defaultReads;
    void MaterializeDefaults(LNode& n, const Vars* vars) const;

    static std::string ControlName(std::string control);
    const LNode* FindControl(const std::string& name, bool siblingOnly, bool ancestorOnly = false) const;
    const LNode* FindViewSource(const LNode& node, const json::Value& binding, const Vars* vars) const;

    void WrapFinal(LNode& n);


    bool Lookup(const LNode& n, const std::string& name, const Vars* vars, json::Value& out) const;

    json::Value Resolve(const LNode& n, const json::Value& v, const Vars* vars) const;

    void ApplyBindings(LNode& n, const std::vector<Collection>& collections, const Vars* vars,
                       bool parentVisible);

    json::Value ResolveValue(const LNode& n, const json::Value& v, const Vars* vars) const;
    static bool Dynamic(const json::Value& v);
    void ResolveProps(LNode& n, const Vars* vars, bool dynamicOnly = false);

    std::string ResolveText(LNode& n, const Vars* vars);
    void ResolveCycler(LNode& n) const;

    void RunAnimation(const std::string& ref, const std::string& ns, const std::string& key, LNode* n,
                      std::unordered_map<std::string, json::Value>& out, const Vars* vars = nullptr,
                      const json::Value* inlineHead = nullptr);

    void ApplyAnimations(LNode& n, const std::string& instanceKey, const Vars* vars);

    std::string AnimKey(const LNode& n) const;

    float AnimatedAlpha(const std::string& reference, std::string_view path) const;

    void GridDimensions(const LNode& n, int& cols, int& rows) const;

    static bool StackVertical(const LNode& n);

    void SizeSpecs(LNode& n, Dim& w, Dim& h) const;

    void Intrinsic(LNode& n, float pw, const Dim& wd, float& iw, float& ih);

    float FontScale(const LNode& n) const;


    struct WidthKey {
        std::string text;
        uint32_t scale;
        FontKind font;
        bool operator==(const WidthKey&) const = default;
    };

    struct WidthHash {
        size_t operator()(const WidthKey& key) const {
            return std::hash<std::string>{}(key.text) ^ (static_cast<size_t>(key.scale) * 0x9e3779b9u) ^
                   static_cast<size_t>(key.font);
        }
    };

    mutable std::unordered_map<WidthKey, float, WidthHash> widths;
    float Measure(const std::string& text, float scale, FontKind font) const;

    float LineHeight(float scale, FontKind font) const;

    void LayoutText(const std::string& text, float scale, FontKind font, float wrapWidth, int& lines,
                    float& width, bool splitLongWords) const;

    void ClampSize(const LNode& n, float pw, float ph, float& w, float& h, int onlyAxis = -1) const;

    void MeasureChildren(LNode& n, std::vector<LNode*>& live, float w, float h, bool isStack, bool vertical,
                         bool isGrid);

    bool KnownAtFirst(const Dim& d, float parent, float fill, float sib, float intrinsic) const;

    void GridShape(const LNode& n, const std::vector<LNode*>& live, float width, float height, int& cols,
                   int& rows) const;

    static bool GridVertical(const LNode& grid);

    static bool GridCell(const LNode& grid, const LNode& child, size_t index, int cols, int rows, size_t& col,
                         size_t& row);

    void GridMetrics(LNode& n, const std::vector<LNode*>& live, float availW, float availH,
                     std::vector<float>& colWidth, std::vector<float>& rowHeight) const;

    void GridExtent(LNode& n, std::vector<LNode*>& live, float availW, float availH, float& w,
                    float& h) const;

    void PlaceGrid(LNode& n, std::vector<LNode*>& live, float ax, float ay);

    static void AnchorFraction(const std::string& name, float& fx, float& fy);

    void AnchorPosition(const LNode& k, float pw, float ph, float& x, float& y) const;

    void Offset(const LNode& k, float pw, float ph, float& x, float& y) const;
    void ApplyOffsetBinding(LNode& n, std::string_view target, const Vars* vars) const;
};
}
