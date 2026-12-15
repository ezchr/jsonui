#include "jsonui/detail/LabelText.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"
#include "jsonui/detail/layout/Dimensions.hpp"
#include "jsonui/detail/layout/Evaluator.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <optional>
#include <unordered_map>

namespace jsonui::engine::layout {
namespace {
double Ease(std::string name, double t) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    t = std::clamp(t, 0.0, 1.0);
    if (name.empty() || name == "linear")
        return t;
    constexpr double kSpringPi = 3.14159265358979323846;
    if (name == "spring") // iTween-style spring (the EasingType::Spring curve)
        return (std::sin(t * kSpringPi * (0.2 + 2.5 * t * t * t)) * std::pow(1 - t, 2.2) + t) *
               (1 + 1.2 * (1 - t));
    const bool in = !name.starts_with("in_out_") && name.starts_with("in_");
    const bool out = name.starts_with("out_");
    const bool inOut = name.starts_with("in_out_");
    std::string kind = name;
    if (inOut)
        kind = name.substr(7);
    else if (in)
        kind = name.substr(3);
    else if (out)
        kind = name.substr(4);
    constexpr double kPi = 3.14159265358979323846;
    auto easeIn = [&](double x) -> double {
        if (kind == "sine")
            return 1 - std::cos(x * kPi / 2);
        if (kind == "quad")
            return x * x;
        if (kind == "cubic")
            return x * x * x;
        if (kind == "quart")
            return x * x * x * x;
        if (kind == "quint")
            return x * x * x * x * x;
        if (kind == "expo")
            return x == 0 ? 0 : std::pow(2.0, 10 * x - 10);
        if (kind == "circ")
            return 1 - std::sqrt(1 - x * x);
        if (kind == "back") {
            const double c1 = 1.70158;
            return (c1 + 1) * x * x * x - c1 * x * x;
        }
        if (kind == "elastic") {
            if (x == 0 || x == 1)
                return x;
            return -std::pow(2.0, 10 * x - 10) * std::sin((x * 10 - 10.75) * (2 * kPi / 3));
        }
        if (kind == "bounce") {
            const double y = 1 - x;
            const double n1 = 7.5625, d1 = 2.75;
            double b;
            if (y < 1 / d1)
                b = n1 * y * y;
            else if (y < 2 / d1) {
                const double z = y - 1.5 / d1;
                b = n1 * z * z + 0.75;
            } else if (y < 2.5 / d1) {
                const double z = y - 2.25 / d1;
                b = n1 * z * z + 0.9375;
            } else {
                const double z = y - 2.625 / d1;
                b = n1 * z * z + 0.984375;
            }
            return 1 - b;
        }
        if (kind == "spring") {
            return 1 - std::exp(-6 * x) * std::cos(x * 2 * kPi * 2);
        }
        return x;
    };
    if (kind == "spring")
        return std::clamp(1 - std::exp(-6 * t) * std::cos(t * 4 * kPi), -0.5, 1.5);
    if (in)
        return easeIn(t);
    if (out)
        return 1 - easeIn(1 - t);
    if (inOut)
        return t < 0.5 ? easeIn(t * 2) / 2 : 1 - easeIn((1 - t) * 2) / 2;
    return t;
}

json::Value LerpJson(const json::Value& a, const json::Value& b, double t) {
    if (a.IsArray() && b.IsArray()) {
        json::Value out = json::Value::MakeArray();
        for (size_t i = 0; i < std::min(a.ArrayOrEmpty().size(), b.ArrayOrEmpty().size()); i++)
            out.Push(LerpJson(a.ArrayOrEmpty()[i], b.ArrayOrEmpty()[i], t));
        return out;
    }
    if (a.IsNumber() && b.IsNumber())
        return json::Value(a.NumberOr() + (b.NumberOr() - a.NumberOr()) * t);

    const Dim ad = ParseDim(a), bd = ParseDim(b);
    if (ad.empty() || bd.empty())
        return t < 1 ? a : b;
    std::array<double, Term::Fill> terms{};
    for (const Term& term : ad) {
        if (term.kind >= Term::Fill)
            return t < 1 ? a : b;
        terms[term.kind] += term.value * term.sign * (1 - t);
    }
    for (const Term& term : bd) {
        if (term.kind >= Term::Fill)
            return t < 1 ? a : b;
        terms[term.kind] += term.value * term.sign * t;
    }
    constexpr const char* units[] = {"px", "%", "%c", "%cm", "%sm", "%x", "%y"};
    std::string value;
    for (size_t i = 0; i < terms.size(); ++i) {
        if (std::abs(terms[i]) < 0.000001)
            continue;
        if (!value.empty())
            value += terms[i] < 0 ? " - " : " + ";
        else if (terms[i] < 0)
            value += '-';
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.6f", std::abs(terms[i]));
        value += buf;
        value += units[i];
    }
    return value.empty() ? json::Value(0.0) : json::Value(std::move(value));
}

}

void Evaluator::RunAnimation(const std::string& ref, const std::string& ns, const std::string& key, LNode* n,
                             std::unordered_map<std::string, json::Value>& out, const Vars* vars,
                             const json::Value* inlineHead) {
    AnimHost* host = services.anim;
    if (!host || (!inlineHead && (!services.animDef || ref.empty())))
        return;

    struct Step {
        json::Value def;
        double duration = 0;
        std::shared_ptr<const AsepriteAnimation> sprite;
    };

    std::vector<Step> chain;
    std::unordered_map<std::string, size_t> visited;
    size_t loopStart = SIZE_MAX;
    std::string cur = ref, currentNs = ns;
    json::Value inlineDef = inlineHead ? *inlineHead : json::Value();
    while ((!cur.empty() || inlineDef.IsObject()) && chain.size() < 64) {
        if (!cur.empty()) {
            const auto reference = cur.starts_with('@') ? cur.substr(1) : cur;
            const auto qualified = reference.contains('.') ? reference : currentNs + "." + reference;
            const auto hit = visited.find(qualified);
            if (hit != visited.end()) {
                loopStart = hit->second;
                break;
            }
            visited[qualified] = chain.size();
        }
        json::Value def = inlineDef.IsObject() ? std::move(inlineDef)
                          : services.animDef   ? services.animDef(cur, currentNs)
                                               : json::Value();
        inlineDef = {};
        if (vars)
            def = Substitute(def, FlattenVars(vars));
        if (!def.IsObject())
            break;
        Step s;
        const std::string type = def.Find("anim_type") ? def.Find("anim_type")->StringOr("") : "";
        if (type != "alpha" && type != "offset" && type != "size" && type != "uv" && type != "color" &&
            type != "clip" && type != "wait" && type != "flip_book" && type != "aseprite_flip_book")
            break;
        const bool sheet = type == "flip_book" || type == "aseprite_flip_book";
        const auto* authoredDuration = def.Find("duration");
        const auto duration = authoredDuration && n ? ResolveValue(*n, *authoredDuration, vars)
                              : authoredDuration    ? *authoredDuration
                                                    : json::Value();
        s.duration = duration.NumberOr(sheet ? 0.0 : 1.0);
        if (!std::isfinite(s.duration))
            s.duration = sheet ? 0.0 : 1.0;
        s.duration = std::clamp(s.duration, 0.0, 86400.0);
        if (type == "wait" && n) {
            json::Value scaler;
            if (Lookup(*n, "#wait_duration_scaler", vars, scaler) && scaler.IsNumber() &&
                std::isfinite(scaler.NumberOr()))
                s.duration = std::clamp(s.duration * std::max(0.0, scaler.NumberOr()), 0.0, 86400.0);
        }
        if (!sheet)
            s.duration = std::max(0.01, s.duration);
        if (type == "aseprite_flip_book" && n && services.textureAnimation) {
            s.sprite = services.textureAnimation(n->Str("texture"));
            if (s.sprite)
                s.duration = s.sprite->duration;
        } else if (type == "flip_book" && s.duration <= 0) {
            const double fps = std::clamp(def.Find("fps") ? def.Find("fps")->NumberOr(1) : 1.0, 0.01, 1000.0);
            const double frames = std::clamp(
                def.Find("frame_count") ? def.Find("frame_count")->NumberOr(1) : 1.0, 1.0, 16384.0);
            s.duration = frames / fps;
        }
        if ((type == "flip_book" || type == "aseprite_flip_book") && def.Find("reversible") &&
            Truthy(*def.Find("reversible")))
            s.duration *= 2;
        if (const auto dot = cur.find('.'); dot != std::string::npos)
            currentNs = cur.substr(cur.starts_with('@') ? 1 : 0, dot - (cur.starts_with('@') ? 1 : 0));
        const auto* next = def.Find("next");
        cur = next && next->IsString() ? next->StringOrEmpty() : std::string();
        if (next && next->IsObject())
            inlineDef = *next;
        const bool loop = (type == "aseprite_flip_book" || type == "flip_book") &&
                          (!def.Find("looping") || Truthy(*def.Find("looping")));
        if (cur.empty() && !inlineDef.IsObject() && loop && s.duration > 0)
            loopStart = chain.size();
        s.def = std::move(def);
        chain.push_back(std::move(s));
    }
    if (chain.empty())
        return;
    constexpr std::size_t maxTracks = 16384;
    if (!host->recs.contains(key) && host->recs.size() >= maxTracks)
        return;
    auto& rec = host->recs[key];
    const auto signature = inlineHead ? inlineHead->Dump() : std::string();
    if (rec.seen == 0 || rec.step >= chain.size() || rec.definitionSignature != signature) {
        rec = AnimHost::Rec{};
        rec.start = rec.lastTick = rec.activation =
            host->now - (n && artworkDepth == 0 ? std::max(0.0, n->initialAnimationAge) : 0.0);
        rec.definitionSignature = signature;
    }
    rec.seen = host->epoch;
    if (n)
        rec.ownerKey = n->instanceKey;
    rec.lastTick = host->now;
    auto eventSerial = [&](const std::string& name) -> uint64_t {
        if (name.empty())
            return 0;
        host->observedEvents.insert(name);
        const auto it = host->eventSerials.find(name);
        return it == host->eventSerials.end() ? 0 : it->second;
    };
    auto str = [](const json::Value& v, const char* field) {
        const auto* x = v.Find(field);
        return x ? x->StringOr("") : std::string();
    };
    const auto notify = [&](const std::string& name, double time) {
        if (!name.empty())
            host->Notify(
                {name, n ? n->instanceKey : key, n ? n->collection : std::string(), n ? n->index : -1, time});
    };
    const auto& head = chain.front().def;
    const auto& activeDef = chain[rec.step].def;
    const std::string resetName = n ? n->Str("animation_reset_name") : std::string();
    const std::array resetEvents{resetName, str(head, "animation_reset_name"), str(activeDef, "reset_event"),
                                 str(head, "reset_event")};
    uint64_t reset = 0;
    double resetTime = host->now;
    for (const auto& event : resetEvents) {
        const auto serial = eventSerial(event);
        if (serial > reset) {
            reset = serial;
            resetTime = host->events.at(event);
        }
    }
    const bool resettable = !head.Find("resettable") || Truthy(*head.Find("resettable"));
    const auto restart = [&](double time) {
        rec.step = 0;
        rec.stepElapsed = 0;
        rec.started = rec.finished = false;
        rec.written.clear();
        rec.stepFrom = {};
        rec.stepTo = {};
        rec.destroyName.clear();
        rec.transitionEvent.clear();
        rec.activation = std::max(rec.start, time);
    };
    if (reset > rec.resetSerial && resettable) {
        rec.resetSerial = reset;
        rec.playSerial = std::max(rec.playSerial, reset);
        rec.headPlaySerial = std::max(rec.headPlaySerial, reset);
        restart(resetTime);
    }
    const std::string headPlay = str(head, "play_event");
    const auto play = eventSerial(headPlay);
    if ((rec.started || rec.finished || rec.step != 0) && play > rec.headPlaySerial && resettable) {

        rec.playSerial = rec.headPlaySerial;
        restart(host->events.at(headPlay));
    }
    auto currentOf = [&](const std::string& type) -> json::Value {
        if (const auto it = rec.written.find(type); it != rec.written.end())
            return it->second;
        if (n) {
            const auto* v = n->Get(type == "clip" ? "clip_ratio" : type.c_str());
            if (v &&
                (v->IsArray() || v->IsNumber() || (v->IsString() && !v->StringOrEmpty().starts_with('@'))))
                return *v;
        }
        if (type == "alpha")
            return json::Value(1.0);
        if (type == "clip")
            return json::Value(0.0);
        auto z = json::Value::MakeArray();
        const size_t count = type == "color" ? 4 : 2;
        for (size_t i = 0; i < count; ++i)
            z.Push(json::Value(type == "color" ? 1.0 : 0.0));
        return z;
    };
    for (int transitions = 0; !rec.finished && transitions < 64; ++transitions) {
        const auto& step = chain[rec.step];
        const auto& def = step.def;
        const std::string type = str(def, "anim_type");
        const std::string gate = str(def, "play_event");
        if (!rec.started) {
            if (!gate.empty()) {
                const uint64_t serial = eventSerial(gate);
                if (serial <= rec.playSerial)
                    break;
                const double eventTime = host->events.at(gate);

                if (rec.step != 0 && eventTime < rec.activation)
                    break;
                rec.playSerial = serial;
                if (rec.step == 0)
                    rec.headPlaySerial = serial;
                rec.activation = std::max(rec.activation, eventTime);
                if (gate.starts_with("screen.")) {
                    rec.transitionEvent = gate;

                    double duration = 0;
                    for (size_t i = rec.step; i < chain.size(); ++i) {
                        if (i != rec.step && !str(chain[i].def, "play_event").empty())
                            break;
                        duration += chain[i].duration;
                    }
                    rec.transitionUntil = rec.activation + duration;
                }
            }
            rec.started = true;
            rec.stepStart = rec.activation;
            rec.stepDuration = step.duration;
            const auto endpoint = [&](const char* field, const json::Value& fallback) {
                const auto* authored = def.Find(field);
                if (!authored)
                    return fallback;
                auto resolved = n ? ResolveValue(*n, *authored, vars) : *authored;
                return resolved.IsNull() ? fallback : resolved;
            };
            rec.stepFrom = endpoint("from", currentOf(type));
            rec.stepTo = endpoint("to", rec.stepFrom);
            notify(str(def, "start_event"), rec.stepStart);
        }
        const double d = rec.stepDuration;
        const double deadline = rec.stepStart + d;
        const bool complete = host->now >= deadline;
        const double elapsed = complete ? d : std::clamp(host->now - rec.stepStart, 0.0, d);
        double sample = elapsed;
        if ((type == "flip_book" || type == "aseprite_flip_book") && def.Find("reversible") &&
            Truthy(*def.Find("reversible")) && d > 0)
            sample = elapsed <= d / 2 ? elapsed : d - elapsed;
        if (type == "aseprite_flip_book" && step.sprite) {
            if (const auto* frame = step.sprite->Sample(sample, false)) {
                auto uv = json::Value::MakeArray();
                uv.Push(json::Value(frame->x));
                uv.Push(json::Value(frame->y));
                rec.written["uv"] = std::move(uv);
                if (n && !n->Get("uv_size")) {
                    auto size = json::Value::MakeArray();
                    size.Push(json::Value(frame->w));
                    size.Push(json::Value(frame->h));
                    rec.written["uv_size"] = std::move(size);
                }
            }
        } else if (type == "flip_book") {
            const double fps = std::clamp(def.Find("fps") ? def.Find("fps")->NumberOr(1) : 1.0, 0.01, 1000.0);
            const int frames = static_cast<int>(std::clamp(
                def.Find("frame_count") ? def.Find("frame_count")->NumberOr(1) : 1.0, 1.0, 16384.0));
            const int frame =
                static_cast<int>(std::clamp(std::floor(sample * fps), 0.0, static_cast<double>(frames - 1)));
            double ix = 0, iy = 0, sx = 0, sy = 0;
            if (const auto* uv = def.Find("initial_uv");
                uv && uv->IsArray() && uv->ArrayOrEmpty().size() >= 2) {
                ix = uv->ArrayOrEmpty()[0].NumberOr(0);
                iy = uv->ArrayOrEmpty()[1].NumberOr(0);
            }
            if (const auto* fs = def.Find("frame_step");
                fs && fs->IsArray() && fs->ArrayOrEmpty().size() >= 2) {
                sx = fs->ArrayOrEmpty()[0].NumberOr(0);
                sy = fs->ArrayOrEmpty()[1].NumberOr(0);
            } else if (const auto* fs = def.Find("frame_step"); fs && fs->IsNumber()) {
                if (str(def, "orientation") == "vertical")
                    sy = fs->NumberOr();
                else
                    sx = fs->NumberOr();
            } else if (n) {
                const auto* uv = n->Get("uv_size");
                if (uv && uv->IsArray() && uv->ArrayOrEmpty().size() >= 2) {
                    if (str(def, "orientation") == "vertical")
                        sy = uv->ArrayOrEmpty()[1].NumberOr(0);
                    else
                        sx = uv->ArrayOrEmpty()[0].NumberOr(0);
                }
            }
            auto uv = json::Value::MakeArray();
            uv.Push(json::Value(ix + sx * frame));
            uv.Push(json::Value(iy + sy * frame));
            rec.written["uv"] = std::move(uv);
        } else if (type == "alpha" || type == "offset" || type == "size" || type == "uv" || type == "color" ||
                   type == "clip") {
            auto value = elapsed >= d ? rec.stepTo
                                      : LerpJson(rec.stepFrom, rec.stepTo,
                                                 Ease(str(def, "easing"), d > 0 ? elapsed / d : 1));
            if (type == "alpha" && value.IsNumber() && def.Find("scale_from_starting_alpha") &&
                Truthy(*def.Find("scale_from_starting_alpha")))
                value = json::Value(value.NumberOr() * (n ? n->Num("alpha", 1) : 1));
            rec.written[type] = std::move(value);
        }
        if (!complete) {
            rec.stepElapsed = elapsed;
            host->animating = true;

            if (n && (loopStart == SIZE_MAX || rec.step < loopStart)) {
                const size_t limit = std::min(chain.size(), loopStart);
                for (size_t j = rec.step; j < limit; ++j) {
                    const auto& pending = chain[j].def;
                    if (j != rec.step && !str(pending, "play_event").empty())
                        break;
                    const auto property = str(pending, "anim_type");
                    if (property == "alpha" || property == "size" || property == "offset" ||
                        property == "clip") {
                        n->layoutAnimationPending = true;
                        break;
                    }
                }
            }
            break;
        }
        notify(str(def, "end_event"), deadline);
        const auto* destroy = def.Find("destroy_at_end");
        if (destroy && n) {
            const std::string name = destroy->IsBool() && destroy->BoolOr() ? n->id : destroy->StringOr("");

            for (const auto* scope = activeScope; !name.empty() && scope; scope = scope->parent) {
                if (scope->owner && scope->owner->id == name) {
                    rec.destroyName = scope->owner->instanceKey;
                    break;
                }
            }
            if (!rec.destroyName.empty()) {
                host->destroyed.insert(rec.destroyName);
                rec.finished = true;
                host->animating = true;
                break;
            }
        }
        if (rec.step + 1 < chain.size())
            ++rec.step;
        else if (loopStart != SIZE_MAX) {
            if (loopStart == rec.step && d > 0 && str(def, "start_event").empty() &&
                str(def, "end_event").empty()) {

                const auto remainder = std::fmod(std::max(0.0, host->now - deadline), d);
                rec.stepElapsed = 0;
                rec.activation = rec.stepStart = host->now - remainder;
                continue;
            }
            rec.step = loopStart;
        } else {
            rec.finished = true;
            if (def.Find("reset_on_end") && Truthy(*def.Find("reset_on_end")))
                rec.written.clear();
            break;
        }
        rec.stepElapsed = 0;
        rec.started = false;
        const auto* noFastForward = chain[rec.step].def.Find("disable_anim_fast_forward");
        rec.activation =
            ((n && n->Bool("disable_anim_fast_forward", false)) || (noFastForward && Truthy(*noFastForward)))
                ? host->now
                : deadline;
        if (transitions == 63) {

            rec.activation = host->now;
            host->animating = true;
        }
    }
    for (const auto& [prop, value] : rec.written)
        out.insert_or_assign(prop, value);
}

void Evaluator::ApplyAnimations(LNode& n, const std::string& instanceKey, const Vars* vars) {
    if (!services.anim || !n.src)
        return;
    services.anim->evaluatedAnimationOwners.emplace(instanceKey);
    const auto isTrack = [](const json::Value* v) {
        return v && ((v->IsString() && v->StringOrEmpty().starts_with('@')) ||
                     (v->IsObject() && v->Find("anim_type")));
    };
    constexpr const char* properties[] = {"alpha", "offset", "size", "uv", "color", "clip_ratio"};
    if (!n.Get("anims") && std::none_of(std::begin(properties), std::end(properties), [&](const char* name) {
            return isTrack(n.Get(name));
        }))
        return;
    Volatile(); // animated: its properties change with time
    if (artworkDepth > 0) {
        n.hasArtworkAnimation = true;
        if (!artworkAnimationActive)
            return; // no clock or events for a state control which is not being presented
    }
    std::unordered_set<std::string> seen;
    std::unordered_map<std::string, json::Value> out;
    std::unordered_map<std::string, uint64_t> priorities;
    auto run = [&](const json::Value& v, const std::string& slot) {
        std::string key;
        std::unordered_map<std::string, json::Value> changes;
        if (v.IsString() && v.StringOrEmpty().starts_with('@') && seen.insert(v.StringOrEmpty()).second) {
            key = instanceKey + "|" + v.StringOrEmpty();
            RunAnimation(v.StringOrEmpty(), n.src->ns, key, &n, changes, vars);
        } else if (v.IsObject() && v.Find("anim_type")) {
            key = instanceKey + "|inline:" + slot;
            RunAnimation("", n.src->ns, key, &n, changes, vars, &v);
        }
        if (key.empty())
            return;
        const auto rec = services.anim->recs.find(key);
        const auto serial = rec == services.anim->recs.end() ? 0 : rec->second.playSerial;
        for (auto& [prop, value] : changes) {
            if (serial < priorities[prop])
                continue;
            priorities[prop] = serial;
            out.insert_or_assign(prop, std::move(value));
        }
    };
    if (const auto* list = n.Get("anims")) {
        constexpr std::size_t maxEntries = 256;
        if (list->IsArray()) {
            for (size_t i = 0; i < std::min(list->ArrayOrEmpty().size(), maxEntries); ++i)
                run(list->ArrayOrEmpty()[i], "anims:" + std::to_string(i));
        } else if (list->IsObject() && !list->Find("anim_type")) {
            std::size_t count = 0;
            for (const auto& [name, track] : list->ObjectOrEmpty()) {
                if (count++ >= maxEntries)
                    break;
                run(track, "anims:name:" + name);
            }
        } else {
            run(*list, "anims:single");
        }
    }
    for (const char* key : {"alpha", "offset", "size", "uv", "color", "clip_ratio"})
        if (const auto* v = n.Get(key))
            run(*v, key);
    for (auto& [type, value] : out) {
        if (type == "clip") {
            if (value.IsNumber())
                n.bag.Set("#clip_ratio", value);
        } else
            n.p.Set(type, value);
    }
}

const std::string& Evaluator::AnimKey(const LNode& n) const {
    return n.instanceKey.empty() ? n.id : n.instanceKey;
}

float Evaluator::AnimatedAlpha(const std::string& reference, std::string_view path) const {
    if (services.alphaOverride) {
        if (const auto alpha = services.alphaOverride(reference, path))
            return *alpha;
    }
    return 1.0f;
}

}
