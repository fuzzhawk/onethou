#include "RandomView.h"

#include "../core/FileIo.h"
#include "../platform/FileDialog.h"

#include <algorithm>
#include <cstdio>

namespace onethou::app {

using acm::ui::theme;

int RandomView::fileCount(const std::string& folder, bool recursive) {
    const std::string key = folder + (recursive ? "|r" : "|f");
    if (auto it = counts_.find(key); it != counts_.end()) return it->second;
    const int n = static_cast<int>(project::collectAudioFiles(folder, recursive).size());
    counts_[key] = n;
    return n;
}

void RandomView::useFolder(const std::string& path) {
    const std::string folder = acm::directoryExists(path) ? path : acm::pathParent(path);
    settings_.pads[static_cast<std::size_t>(selectedRow_)].folder = folder;
    selectedRow_ = std::min(selectedRow_ + 1, mpc::kPads - 1);
}

void RandomView::roll() {
    auto s = settings_;
    if (useKitAsTemplate_) s.templateKit = ctx_->kit;
    else s.templateKit = project::Kit{};
    s.seed = static_cast<std::uint32_t>(seed_);
    rollError_.clear();
    rolled_ = project::generateRandomKits(s, &rollError_);
    rolledSelected_ = rolled_.empty() ? -1 : 0;
}

void RandomView::exportPrograms() {
    if (ctx_->job->busy()) return;
    auto s = settings_;
    s.templateKit = useKitAsTemplate_ ? ctx_->kit : project::Kit{};
    s.seed = static_cast<std::uint32_t>(seed_);
    std::string error;
    if (project::generateRandomKits(s, &error).empty()) {
        ctx_->notify(error, true);
        return;
    }
    const std::string parent = acm::platform::pickFolderDialog(
        ctx_->window, "Export to which folder? (a folder named after the prefix is made inside it)",
        ctx_->lastExportFolder);
    if (parent.empty()) return;
    ctx_->lastExportFolder = parent;
    const std::string name = mpc::sanitiseName(s.namePrefix.empty() ? "RANDOM" : s.namePrefix);
    const std::string folder = acm::pathJoin(parent, name);
    auto report = std::make_shared<project::ExportReport>();
    Context* ctx = ctx_;
    ctx_->onJobDone = [ctx, report, name] { ctx->showReport(*report, "Randomized programs \"" + name + "\""); };
    ctx_->job->start("Exporting random programs", [s, folder, report](const auto& progress) {
        *report = project::exportRandomKits(s, folder, progress);
        return std::string{};
    });
}

void RandomView::render(const Rect& bounds) {
    Ui& ui = *ctx_->ui;
    const auto& t = theme();
    DrawList& d = ui.draw();
    ui.pushId("random");

    Rect area = bounds.deflated(t.padding);
    const float settingsWidth = std::min(t.scaled(360.0f), area.width * 0.36f);
    Rect side = area.removeFromRight(settingsWidth);
    area.removeFromRight(t.padding * 1.5f);

    // -- pad rows ------------------------------------------------------------------
    Rect banks = area.removeFromTop(t.rowHeight + t.scaled(4.0f));
    const float bw = (banks.width - t.smallPadding * 3) / 4.0f;
    for (int b = 0; b < 4; ++b) {
        int set = 0;
        for (int p = b * 16; p < b * 16 + 16; ++p) set += settings_.pads[static_cast<std::size_t>(p)].folder.empty() ? 0 : 1;
        char label[32];
        std::snprintf(label, sizeof(label), "BANK %c  %d", 'A' + b, set);
        Rect r = banks.removeFromLeft(bw);
        banks.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id(label), r, label, Ui::ButtonStyle::Toggle, bank_ == b)) bank_ = b;
    }
    area.removeFromTop(t.smallPadding);
    ui.label(area.removeFromTop(t.smallRowHeight),
             "Drag a folder from the browser onto a pad row (or double-click a folder to fill the selected row).",
             t.textFaint, t.fontSmall);
    area.removeFromTop(t.smallPadding);

    const float rowH = t.rowHeight + t.scaled(4.0f);
    for (int i = 0; i < 16; ++i) {
        const int pad = bank_ * 16 + i;
        auto& src = settings_.pads[static_cast<std::size_t>(pad)];
        Rect row = area.removeFromTop(rowH);
        area.removeFromTop(t.scaled(2.0f));
        ui.pushId(static_cast<std::uint64_t>(pad + 1));

        const bool selected = pad == selectedRow_;
        const bool dropHover = ui.dragging() && row.contains(ui.input().mousePosition);
        d.addRectFilled(row, selected ? t.panelRaised : t.panel, t.cornerRadius);
        d.addRect(row, dropHover ? t.control : (selected ? t.accent : t.border), 1.0f, t.cornerRadius);

        Rect r = row.deflated(t.scaled(3.0f));
        Rect labelRect = r.removeFromLeft(t.scaled(42.0f));
        bool hovered = false, held = false;
        if (ui.buttonBehaviour(ui.id("sel"), labelRect, hovered, held)) selectedRow_ = pad;
        ui.label(labelRect, mpc::padLabel(pad), selected ? t.accent : t.textDim, t.fontUiBold);

        Rect clear = r.removeFromRight(r.height);
        Rect browse = r.removeFromRight(t.scaled(70.0f));
        r.removeFromRight(t.smallPadding);
        Rect rec = r.removeFromRight(t.scaled(90.0f));
        Rect count = r.removeFromRight(t.scaled(70.0f));

        if (src.folder.empty()) {
            ui.label(r, "-", t.textFaint, t.fontSmall);
        } else {
            d.addTextClipped(ui.font(t.fontSmall), r, t.text, src.folder);
            char text[32];
            const int n = fileCount(src.folder, src.recursive);
            std::snprintf(text, sizeof(text), "%d file%s", n, n == 1 ? "" : "s");
            ui.label(count, text, n ? t.textDim : t.danger, t.fontSmall, DrawList::Align::Right);
        }
        ui.checkbox(ui.id("rec"), rec, "subfolders", src.recursive);
        if (ui.button(ui.id("browse"), browse, "Folder...", Ui::ButtonStyle::Ghost)) {
            const std::string f = acm::platform::pickFolderDialog(ctx_->window, "Sounds for pad " + mpc::padLabel(pad),
                                                                  src.folder);
            if (!f.empty()) src.folder = f;
            selectedRow_ = pad;
        }
        if (ui.iconButton(ui.id("clear"), clear, Ui::Icon::Cross, t.textDim, false, !src.folder.empty()))
            src.folder.clear();

        if (ui.acceptDrop(row, "folder")) { src.folder = ui.dragPayload(); selectedRow_ = pad; }
        if (ui.acceptDrop(row, "file")) { src.folder = acm::pathParent(ui.dragPayload()); selectedRow_ = pad; }
        if (!ui.input().droppedFiles.empty() && row.contains(ui.input().dropPosition)) {
            const auto& f = ui.input().droppedFiles.front();
            src.folder = acm::directoryExists(f) ? f : acm::pathParent(f);
        }
        ui.popId();
    }

    // -- settings ------------------------------------------------------------------
    d.addRectFilled(side, t.panel, t.cornerRadiusLarge);
    d.addRect(side, t.border, 1.0f, t.cornerRadiusLarge);
    Form form(ui, side.deflated(t.padding), 120.0f);
    form.header("RANDOMIZER");
    form.intRow("Programs", settings_.programCount, 1, 999);
    {
        std::string prefix = settings_.namePrefix;
        if (form.textRow("Name prefix", prefix, "RANDOM")) settings_.namePrefix = mpc::sanitiseName(prefix, 12);
    }
    form.intRow("Seed (0=random)", seed_, 0, 999999);
    form.checkRow("Use Kit tab as template", useKitAsTemplate_);
    {
        Rect r = form.row(t.smallRowHeight * 2.0f);
        ui.label(r.removeFromTop(t.smallRowHeight), "Mute groups, filters, levels, notes and tuning", t.textFaint, t.fontSmall);
        ui.label(r, "come from the kit you are editing.", t.textFaint, t.fontSmall);
    }
    if (useKitAsTemplate_) form.checkRow("Keep kit's other pads", settings_.keepTemplateSamples);
    form.header("RENDER");
    form.checkRow("Normalise", settings_.render.normalise);
    form.checkRow("Make mono", settings_.render.forceMono);
    bool trim = settings_.render.trimSilenceDb > -120.0f;
    if (form.checkRow("Trim leading silence", trim)) settings_.render.trimSilenceDb = trim ? -50.0f : -120.0f;

    form.space(6.0f);
    {
        Rect r = form.row(t.rowHeight + t.scaled(6.0f));
        const float w = (r.width - t.smallPadding) / 2.0f;
        if (ui.button(ui.id("roll"), r.removeFromLeft(w), "Roll preview")) roll();
        r.removeFromLeft(t.smallPadding);
        if (ui.button(ui.id("export"), r, "Export programs...", Ui::ButtonStyle::Primary, false, !ctx_->job->busy()))
            exportPrograms();
    }
    if (!rollError_.empty()) ui.label(form.row(), rollError_, t.danger, t.fontSmall);

    if (!rolled_.empty()) {
        form.header("PREVIEW");
        Rect list = form.area;
        const float h = t.smallRowHeight + t.scaled(2.0f);
        const Rect content = ui.beginScroll(ui.id("rolled"), list, h * static_cast<float>(rolled_.size()) + t.rowHeight * 2);
        Rect c = content;
        for (std::size_t k = 0; k < rolled_.size(); ++k) {
            Rect r = c.removeFromTop(h);
            if (ui.button(ui.idFrom(&rolled_[k], static_cast<int>(k)), r, rolled_[k].name, Ui::ButtonStyle::Toggle,
                          rolledSelected_ == static_cast<int>(k)))
                rolledSelected_ = static_cast<int>(k);
        }
        if (rolledSelected_ >= 0 && onOpenInKitEditor) {
            c.removeFromTop(t.smallPadding);
            if (ui.button(ui.id("openkit"), c.removeFromTop(t.rowHeight), "Open selected in Kit tab"))
                onOpenInKitEditor(rolled_[static_cast<std::size_t>(rolledSelected_)]);
        }
        ui.endScroll();
    }
    ui.popId();
}

} // namespace onethou::app
