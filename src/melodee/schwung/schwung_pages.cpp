// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/schwung_pages.h"
#include "melodee/schwung/device.h"
#include "melodee/plugin/plugin_screen.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <sstream>
#include <utility>

// The seam, in the binary as the web page's files are: make runs at the
// repository's root, or a product's build names melodee-sample's to the
// assembler (-Wa,-I).
asm(R"(
    .section .rodata
    .global melodee_schwung_pages_start
melodee_schwung_pages_start:
    .incbin "src/melodee/schwung/host.js"
    .global melodee_schwung_pages_end
melodee_schwung_pages_end:
    .byte 0
    .previous
)");

extern "C" const char melodee_schwung_pages_start[], melodee_schwung_pages_end[];

namespace schwung {

namespace {

std::string text(const juce::var& value) { return value.isVoid() || value.isUndefined() ? std::string() : value.toString().toStdString(); }

std::atomic<uint64_t> loads {0}; // each SchwungPages its number

// The device's words for Schwung's footer keys (Device::page_keys), as host.js reads them: {"JOG": "TURN", ...}, the
// ones it keeps left out; "{}" none.
std::string page_keys() {
    auto* words = new juce::DynamicObject();
    if (const PageKeys* k = device().page_keys)
        for (const auto& [schwung_word, own] : {std::pair<const char*, const char*> {"JOG", k->jog}, {"CLK", k->click}, {"BACK", k->back},
                                                {"SHFT", k->shift}, {"MUTE", k->mute}, {"KNB", k->knobs}, {"RELEASE", k->release}})
            if (own && *own) words->setProperty(schwung_word, juce::String(own));
    return juce::JSON::toString(juce::var(words), true).toStdString();
}

} // namespace

std::string SchwungPages::shared_folder() {
    const std::string root = device().code_root();
    if (root.empty()) return {};
    const std::string folder = root + "/shared";
    std::error_code error;
    return std::filesystem::exists(std::filesystem::path(folder) / "param_pages" / "page_controller.mjs", error) ? folder : std::string();
}

std::unique_ptr<SchwungPages> SchwungPages::load(CanvasPage::Host host, Hooks hooks, std::string& error) {
    if (shared_folder().empty()) { error = "no Schwung shared code"; return nullptr; }
    std::unique_ptr<SchwungPages> pages(new SchwungPages());
    auto* self = pages.get();
    self->hooks = std::move(hooks);
    self->states = self->hooks.page_states;
    self->record = self->hooks.preset_record;
    self->number = ++loads;
    self->pads.fill(-1);
    auto read = host.read ? std::move(host.read) : [get = host.get](const std::string& key) { return std::optional<std::string>(get(key)); };
    auto set = std::move(host.set);
    const bool naming = bool(host.text_entry); // the device's naming screen can be asked
    host.read = [read, self, naming](const std::string& key) -> std::optional<std::string> { // Schwung's three answers
        if (key.rfind("melodee:", 0) != 0) return read(key);
        if (key == "melodee:entry") return std::exchange(self->entry, std::string());
        if (key == "melodee:shift") return std::string(self->hooks.shift && self->hooks.shift() ? "1" : "0");
        if (key == "melodee:reader") return std::string(self->hooks.reader && self->hooks.reader() ? "1" : "0");
        if (key == "melodee:page_states") return self->states;
        if (key == "melodee:preset_record") return self->record;
        if (key == "melodee:modules") return self->hooks.modules ? self->hooks.modules() : std::string("[]");
        if (key == "melodee:keys") return page_keys();
        if (key == "melodee:sets") return std::string(device().knob_sets ? "1" : "0");
        if (key == "melodee:naming") return std::to_string(device().own_naming && naming ? melodee::screen_name_most : 0u); // how long a name
        return std::nullopt;
    };
    host.set = [set, self](const std::string& key, const std::string& value) {
        if (key.rfind("melodee:", 0) != 0) { set(key, value); return; }
        if (key == "melodee:status") self->take_status(value);
        else if (key == "melodee:exit") self->exited = true;
        else if (key == "melodee:knob") {
            int knob = -1, colour = 0;
            std::istringstream(value) >> knob >> colour;
            if (knob < 0) self->rings.fill(-1);
            else if (knob < 8) self->rings[size_t(knob)] = colour;
        } else if (key == "melodee:pad_block") {
            bool on = value == "1";
            if (on == self->blocked) return;
            self->blocked = on;
            if (!on) self->pads.fill(-1);
            if (self->hooks.pad_block) self->hooks.pad_block(on);
        } else if (key == "melodee:pad") {
            int note = -1, colour = 0;
            std::istringstream(value) >> note >> colour;
            if (note >= 68 && note < 68 + 32) self->pads[size_t(note - 68)] = colour;
        } else if (key == "melodee:page_states") self->states = value;
        else if (key == "melodee:preset_record") {
            if (value == self->record) return;
            self->record = value;
            if (self->hooks.changed) self->hooks.changed();
        } else if (key == "melodee:say") { if (self->hooks.say) self->hooks.say(value); }
        else if (key == "melodee:action") { if (self->hooks.action) self->hooks.action(value); }
    };
    std::string source(melodee_schwung_pages_start, size_t(melodee_schwung_pages_end - melodee_schwung_pages_start));
    pages->page = CanvasPage::load_source(source, "melodee-schwung-pages.js", std::move(host), error);
    if (!pages->page) return nullptr;
    return pages;
}

void SchwungPages::enter(const std::string& page_name, bool open) {
    auto* what = new juce::DynamicObject();
    what->setProperty("slot", hooks.slot);
    what->setProperty("component", juce::String(hooks.component));
    what->setProperty("module", juce::String(hooks.module_id));
    what->setProperty("name", juce::String(hooks.module_name));
    what->setProperty("abbrev", juce::String(hooks.module_abbrev));
    what->setProperty("dir", juce::String(hooks.module_dir));
    what->setProperty("presets", hooks.presets);
    what->setProperty("instrument", hooks.instrument);
    if (!page_name.empty()) {
        what->setProperty("page", juce::String(page_name));
        what->setProperty("enter", open);
    }
    entry = juce::JSON::toString(juce::var(what), true).toStdString();
    exited = false;
}

void SchwungPages::frame(juce::Graphics& g) {
    CanvasPage::Frame frame;
    frame.key = "schwung";
    frame.clear = false; // Schwung's screen code clears for itself; its host never does
    page->draw(g, {}, frame);
}

void SchwungPages::midi(uint8_t status, uint8_t number, uint8_t value) { page->midi(status, number, value); }

void SchwungPages::release_pads() {
    if (!blocked) return;
    blocked = false;
    pads.fill(-1);
    if (hooks.pad_block) hooks.pad_block(false);
}

void SchwungPages::take_status(const std::string& json) {
    auto parsed = juce::JSON::parse(juce::String(json));
    if (!parsed.isObject()) return;
    Status next;
    next.view = text(parsed["view"]);
    next.page = text(parsed["page"]);
    next.kind = text(parsed["kind"]);
    next.canvas = bool(parsed["canvas"]);
    next.picker = bool(parsed["picker"]);
    next.typing = bool(parsed["typing"]);
    next.warning = bool(parsed["warning"]);
    next.text = text(parsed["text"]);
    next.title = text(parsed["title"]);
    next.said = text(parsed["said"]);
    next.card = text(parsed["card"]);
    next.index = parsed["index"].isVoid() ? -1 : int(parsed["index"]);
    next.deep = bool(parsed["deep"]);
    next.asking = bool(parsed["asking"]);
    next.at = text(parsed["at"]);
    if (auto* knobs = parsed["knobs"].getArray())
        for (const auto& k : *knobs) {
            Status::Knob knob;
            if (k.isObject()) {
                knob.on = true;
                knob.key = text(k["key"]);
                knob.name = text(k["name"]);
                knob.value = text(k["value"]);
            }
            next.knobs.push_back(std::move(knob));
        }
    if (auto* pairs = parsed["footer"].getArray())
        for (const auto& pair : *pairs)
            if (auto* two = pair.getArray(); two && two->size() == 2) next.footer.emplace_back(text((*two)[0]), text((*two)[1]));
    if (auto* pairs = parsed["drawn"].getArray())
        for (const auto& pair : *pairs)
            if (auto* two = pair.getArray(); two && two->size() == 2) next.drawn.emplace_back(text((*two)[0]), text((*two)[1]));
    if (auto* rows = parsed["rows"].getArray())
        for (const auto& row : *rows)
            if (auto* two = row.getArray(); two && two->size() == 2) next.rows.emplace_back(text((*two)[0]), text((*two)[1]));
    shown = std::move(next);
}

} // namespace schwung
