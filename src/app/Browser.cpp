#include "Browser.h"

#include "../audio/Loader.h"
#include "../core/AppPaths.h"

#include <algorithm>
#include <cctype>

namespace onethou::app {

using acm::ui::theme;
using acm::ui::MouseButton;
namespace key = acm::ui::key;

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Every word of the query has to appear in the name (or its folder).
bool matches(const std::string& haystackLower, const std::vector<std::string>& words) {
    for (const auto& w : words)
        if (haystackLower.find(w) == std::string::npos) return false;
    return true;
}

std::vector<std::string> splitWords(const std::string& q) {
    std::vector<std::string> words;
    std::string current;
    for (char c : lower(q)) {
        if (c == ' ') {
            if (!current.empty()) words.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) words.push_back(current);
    return words;
}

std::string sizeText(std::int64_t bytes) {
    char text[32];
    if (bytes < 1024 * 1024) std::snprintf(text, sizeof(text), "%lld K", static_cast<long long>(bytes / 1024));
    else std::snprintf(text, sizeof(text), "%.1f M", bytes / (1024.0 * 1024.0));
    return text;
}

} // namespace

Browser::Browser() = default;

Browser::~Browser() { stopSearch(); }

void Browser::navigateTo(const std::string& folder) {
    if (folder.empty()) return;
    stopSearch();
    query_.clear();
    folder_ = folder;
    pathEdit_ = folder;
    selectedIndex_ = -1;
    refresh();
}

void Browser::refresh() {
    entries_.clear();
    for (const auto& e : acm::listDirectory(folder_)) {
        if (e.name.empty() || e.name[0] == '.' || e.name[0] == '$') continue;
        if (!e.isDirectory && !audio::isAudioFile(e.fullPath)) continue;
        entries_.push_back({ e.name, e.fullPath, {}, e.isDirectory, e.size });
    }
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        if (a.isDirectory != b.isDirectory) return a.isDirectory;
        return lower(a.name) < lower(b.name);
    });
}

void Browser::stopSearch() {
    searchCancel_.store(true);
    if (searchThread_.joinable()) searchThread_.join();
    searchCancel_.store(false);
    searching_.store(false);
}

void Browser::startSearch() {
    stopSearch();
    {
        std::lock_guard<std::mutex> lock(searchMutex_);
        results_.clear();
    }
    resultsSnapshot_.clear();
    selectedIndex_ = -1;
    searchedFor_ = query_;
    if (splitWords(query_).empty()) return;

    scanned_.store(0);
    searching_.store(true);
    const std::string root = folder_;
    const auto words = splitWords(query_);
    searchThread_ = std::thread([this, root, words] {
        std::vector<std::string> stack{ root };
        std::vector<Entry> batch;
        int depthGuard = 0;
        std::size_t found = 0;
        while (!stack.empty() && !searchCancel_.load() && depthGuard < 200000) {
            const std::string dir = stack.back();
            stack.pop_back();
            ++depthGuard;
            for (const auto& e : acm::listDirectory(dir)) {
                if (searchCancel_.load()) break;
                if (e.name.empty() || e.name[0] == '.' || e.name[0] == '$') continue;
                if (e.isDirectory) {
                    stack.push_back(e.fullPath);
                    continue;
                }
                scanned_.fetch_add(1);
                if (!audio::isAudioFile(e.fullPath)) continue;
                std::string relative = dir.size() > root.size() ? dir.substr(root.size() + 1) : std::string{};
                if (!matches(lower(e.name + " " + relative), words)) continue;
                batch.push_back({ e.name, e.fullPath, relative, false, e.size });
            }
            if (!batch.empty()) {
                found += batch.size();
                std::lock_guard<std::mutex> lock(searchMutex_);
                results_.insert(results_.end(), batch.begin(), batch.end());
                batch.clear();
            }
            if (found > 5000) break;
        }
        searching_.store(false);
    });
}

const std::vector<Browser::Entry>& Browser::visible() const {
    return query_.empty() ? entries_ : resultsSnapshot_;
}

void Browser::select(int index, bool preview) {
    const auto& list = visible();
    if (index < 0 || index >= static_cast<int>(list.size())) return;
    selectedIndex_ = index;
    scrollToSelection_ = true;
    const Entry& e = list[static_cast<std::size_t>(index)];
    if (e.isDirectory) return;
    selected_ = e.path;
    if (preview && onPreview) onPreview(e.path);
}

void Browser::render(Ui& ui, const Rect& bounds) {
    const auto& t = theme();
    DrawList& d = ui.draw();
    d.addRectFilled(bounds, t.panel);
    d.addLine({ bounds.right() - 0.5f, bounds.y }, { bounds.right() - 0.5f, bounds.bottom() }, t.border);

    if (!query_.empty()) {
        std::lock_guard<std::mutex> lock(searchMutex_);
        if (resultsSnapshot_.size() != results_.size()) resultsSnapshot_ = results_;
    }

    Rect area = bounds.deflated(t.padding);
    ui.pushId("browser");

    // -- title + places ----------------------------------------------------------
    Rect titleRow = area.removeFromTop(t.rowHeight);
    ui.label(titleRow, "BROWSER", t.text, t.fontUiBold);
    {
        Rect toggle = titleRow.removeFromRight(t.scaled(86.0f));
        ui.checkbox(ui.id("autoplay"), toggle, "auto-play", autoPlay);
    }
    area.removeFromTop(t.smallPadding);

    {
        Rect places = area.removeFromTop(t.rowHeight);
        struct Place { const char* label; std::string path; };
        std::vector<Place> list = {
            { "Music", acm::paths::musicFolder() },
            { "Desktop", acm::paths::desktop() },
            { "Downloads", acm::paths::downloads() },
            { "Docs", acm::paths::documents() },
        };
        const float w = (places.width - t.smallPadding * 3) / 4.0f;
        for (auto& p : list) {
            Rect b = places.removeFromLeft(w);
            places.removeFromLeft(t.smallPadding);
            if (ui.button(ui.id(p.label), b, p.label, Ui::ButtonStyle::Ghost, false, !p.path.empty()))
                navigateTo(p.path);
        }
        area.removeFromTop(t.smallPadding);

        Rect drives = area.removeFromTop(t.rowHeight);
        const auto roots = acm::paths::driveRoots();
        const float dw = t.scaled(34.0f);
        for (const auto& r : roots) {
            if (drives.width < dw) break;
            Rect b = drives.removeFromLeft(dw);
            drives.removeFromLeft(t.smallPadding);
            std::string label = r.substr(0, 2);
            if (ui.button(ui.id(r), b, label, Ui::ButtonStyle::Ghost)) navigateTo(r);
        }
        if (onBrowseForFolder && drives.width > t.scaled(60.0f)) {
            Rect b = drives.removeFromRight(t.scaled(64.0f));
            if (ui.button(ui.id("pick"), b, "Folder...", Ui::ButtonStyle::Ghost)) {
                const std::string picked = onBrowseForFolder();
                if (!picked.empty()) navigateTo(picked);
            }
        }
    }
    area.removeFromTop(t.smallPadding);

    // -- path ------------------------------------------------------------------
    {
        Rect pathRow = area.removeFromTop(t.rowHeight);
        Rect up = pathRow.removeFromLeft(t.rowHeight);
        pathRow.removeFromLeft(t.smallPadding);
        if (ui.iconButton(ui.id("up"), up, Ui::Icon::ChevronUp, t.text)) {
            const std::string parent = acm::pathParent(folder_);
            if (!parent.empty() && parent != folder_) navigateTo(parent);
        }
        if (!ui.editingText(ui.id("path"))) pathEdit_ = folder_;
        if (ui.textField(ui.id("path"), pathRow, pathEdit_, "folder", true)) {
            if (acm::directoryExists(pathEdit_)) navigateTo(pathEdit_);
        }
    }
    area.removeFromTop(t.smallPadding);

    // -- search ----------------------------------------------------------------
    {
        Rect searchRow = area.removeFromTop(t.rowHeight);
        Rect clear = searchRow.removeFromRight(t.rowHeight);
        std::string q = query_;
        ui.textField(ui.id("search"), searchRow, q, "search this folder and below...");
        if (q != query_) {
            query_ = q;
            startSearch();
        }
        if (ui.iconButton(ui.id("clear"), clear, Ui::Icon::Cross, t.textDim, false, !query_.empty())) {
            query_.clear();
            stopSearch();
            resultsSnapshot_.clear();
            selectedIndex_ = -1;
        }
    }
    area.removeFromTop(t.smallPadding);

    if (!query_.empty()) {
        Rect info = area.removeFromTop(t.smallRowHeight);
        char text[96];
        std::snprintf(text, sizeof(text), "%zu found%s  (%d files scanned)", resultsSnapshot_.size(),
                      searching_.load() ? ", searching..." : "", scanned_.load());
        ui.label(info, text, t.textFaint, t.fontSmall);
    }

    // -- keyboard ----------------------------------------------------------------
    const auto& list = visible();
    if (!ui.keyboardCaptured() && ui.hovering(bounds)) {
        if (ui.input().keyPressed(key::Down)) select(std::min(static_cast<int>(list.size()) - 1, selectedIndex_ + 1), autoPlay);
        if (ui.input().keyPressed(key::Up)) select(std::max(0, selectedIndex_ - 1), autoPlay);
        if (ui.input().keyPressed(key::Enter) && selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(list.size())) {
            const Entry& e = list[static_cast<std::size_t>(selectedIndex_)];
            if (e.isDirectory) navigateTo(e.path);
            else if (onActivate) onActivate(e.path);
        }
        if (ui.input().keyPressed(key::Space) && onStopPreview) onStopPreview();
        if (ui.input().keyPressed(key::Backspace) && query_.empty()) {
            const std::string parent = acm::pathParent(folder_);
            if (!parent.empty() && parent != folder_) navigateTo(parent);
        }
    }

    // -- list ------------------------------------------------------------------
    const float rowH = t.smallRowHeight + t.scaled(4.0f);
    const float contentHeight = rowH * static_cast<float>(list.size());
    const acm::ui::UiId scrollId = ui.id("list");
    if (scrollToSelection_ && selectedIndex_ >= 0) {
        const float y = rowH * static_cast<float>(selectedIndex_);
        const float off = ui.scrollOffset(scrollId);
        if (y < off) ui.setScrollOffset(scrollId, y);
        else if (y + rowH > off + area.height) ui.setScrollOffset(scrollId, y + rowH - area.height);
        scrollToSelection_ = false;
    }
    const Rect content = ui.beginScroll(scrollId, area, contentHeight);

    // Only rows in view are laid out: a folder of 20,000 one-shots stays fast.
    const int first = std::max(0, static_cast<int>((area.y - content.y) / rowH) - 1);
    const int last = std::min(static_cast<int>(list.size()), first + static_cast<int>(area.height / rowH) + 3);
    std::string navigate;

    for (int i = first; i < last; ++i) {
        const Entry& e = list[static_cast<std::size_t>(i)];
        const Rect row{ content.x, content.y + rowH * static_cast<float>(i), content.width, rowH };
        const acm::ui::UiId rowId = ui.idFrom(&e, i);
        bool hovered = false, held = false;
        const bool clicked = ui.buttonBehaviour(rowId, row, hovered, held);

        const bool isSelected = i == selectedIndex_;
        if (isSelected) d.addRectFilled(row, t.accentDim.withAlpha(0.35f), t.cornerRadius);
        else if (hovered) d.addRectFilled(row, t.widgetHover, t.cornerRadius);

        Rect rc = row.deflated(t.scaled(2.0f));
        const Rect icon = rc.removeFromLeft(t.scaled(16.0f));
        rc.removeFromLeft(t.scaled(4.0f));
        ui.drawIcon(d, icon, e.isDirectory ? Ui::Icon::Folder : Ui::Icon::Wave,
                    e.isDirectory ? t.control : (isSelected ? t.accent : t.textDim));
        if (!e.isDirectory) {
            const Rect sz = rc.removeFromRight(t.scaled(44.0f));
            d.addTextClipped(ui.font(t.fontSmall), sz, t.textFaint, sizeText(e.size), DrawList::Align::Right);
        }
        if (!e.detail.empty()) {
            const Rect detail = rc.removeFromRight(std::min(rc.width * 0.4f, t.scaled(120.0f)));
            d.addTextClipped(ui.font(t.fontSmall), detail, t.textFaint, e.detail, DrawList::Align::Right);
        }
        d.addTextClipped(ui.font(t.fontUi), rc, isSelected || hovered ? t.text : t.textDim, e.name);

        // Press-and-move drags the file (or folder) out.
        if (held && !ui.dragging() && (ui.input().mousePosition - ui.dragStart()).lengthSquared() > 36.0f)
            ui.beginDrag(e.isDirectory ? "folder" : "file", e.path);

        if (clicked && !ui.dragging()) {
            if (e.isDirectory) {
                navigate = e.path;
            } else if (ui.input().mouseDoubleClicked[static_cast<int>(MouseButton::Left)]) {
                if (onActivate) onActivate(e.path);
            } else {
                select(i, true);
            }
        }
    }
    ui.endScroll();
    ui.popId();

    if (list.empty()) {
        ui.labelDim(area.removeFromTop(t.rowHeight * 2.0f),
                    query_.empty() ? "  no audio files here" : (searching_.load() ? "  searching..." : "  nothing matches"));
    }
    if (!navigate.empty()) navigateTo(navigate);
}

} // namespace onethou::app
