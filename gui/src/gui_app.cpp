/// @file gui_app.cpp
/// @brief logwerk-gui's window: see gui_app.hpp.

#include "gui_app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "file_dialog.hpp"
#include "help.hpp"
#include "imgui.h"
#include "imgui_internal.h"  // The dock builder (the default layout): Dear ImGui's internal API.
#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/export.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/credentials.hpp"
#include "logw/text/format.hpp"
#include "logw/text/sanitize.hpp"
#include "logw/text/width.hpp"
#include "look.hpp"
#include "takt/file/file.hpp"
#include "takt/file/whole_file.hpp"
#include "takt/numeric/float.hpp"
#include "takt/time/clock.hpp"
#include "title_icon.hpp"
#include "widgets.hpp"

namespace logw::gui {
namespace {

/// Columns of characters the level rows need beside a banner; fewer put the banner above them.
constexpr float kMinLevelCharacters{static_cast<float>(kMinLevelColumns)};
/// Largest share of the window's width a picture banner takes.
constexpr float kMaxPictureShare{0.4F};

// The sections: each a window of its own, docked (build_layout()). Their names are their ids in layout.ini. The
// logs of every source together are "All" (its id stays "###Logs" whatever its title); each source's own logs
// window is "<name>###source-<id>".
constexpr const char* kHeaderWindow{"Header"};
constexpr const char* kRunWindow{"Run a command"};
constexpr const char* kToolbarWindow{"Toolbar"};
constexpr const char* kLogsWindow{"All###Logs"};
/// Largest share of the window's height the Header, "Run a command" and the Toolbar take (fit_sections()): content
/// needing more scrolls.
constexpr float kMaxHeaderShare{0.45F};
constexpr float kMaxRunShare{0.4F};
constexpr float kMaxToolbarShare{0.3F};
/// The sections that are as tall as their content: their places in GuiApp::fits_, and their windows.
constexpr std::size_t kFitHeader{0U};
constexpr std::size_t kFitRun{1U};
constexpr std::size_t kFitToolbar{2U};
constexpr std::array<const char*, 3U> kFitWindows{{kHeaderWindow, kRunWindow, kToolbarWindow}};
/// Most dock nodes fit_sections() looks at: a layout with more is left as it is.
constexpr std::size_t kMaxFitNodes{64U};
/// Longest name of a source, in terminal cells (a longer command is cut with "…").
constexpr std::size_t kSourceNameCells{40U};
/// The Toolbar's Source list's width, in font sizes.
constexpr float kSourceListFonts{12.0F};

/// The height the current window needs to show everything it drew in this frame without scrolling: from its top
/// (its title or tab bar included, when it has one) to the bottom of its lowest item, and the padding under it, as
/// Dear ImGui's own auto-fit counts it (CursorMaxPos is where the content ends, CursorStartPos where it starts, both
/// moved up by the scroll). Before End().
float content_height() noexcept {
    const ImGuiWindow* const window{ImGui::GetCurrentWindow()};
    return std::ceil(window->DC.CursorMaxPos.y + window->Scroll.y - window->Pos.y + window->WindowPadding.y);
}

/// The arrow at the top right of a collapsible section, in the card's right padding level with its first row:
/// pointing down while the section is open, right while it is collapsed; a click toggles @p collapsed (kept in
/// layout.ini). Drawn after the section's content, so that it never moves it.
void collapse_arrow(bool& collapsed) noexcept {
    const ImGuiWindow* const window{ImGui::GetCurrentWindow()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float size{ImGui::GetTextLineHeight()};
    const float width{ImGui::GetFontSize()};
    const float right{window->Pos.x + window->Size.x - card_inset() - (style.WindowPadding.x * 0.5F)};
    const ImVec2 at{right - width, window->DC.CursorStartPos.y};
    ImGui::SetCursorScreenPos(at);
    const bool clicked{ImGui::InvisibleButton("##collapse", ImVec2{width, size})};
    const bool hovered{ImGui::IsItemHovered()};
    const ImVec4 color{hovered ? theme_color(ThemeColor::kAccent) : dim_color()};
    constexpr float kArrowScale{0.8F};
    ImGui::RenderArrow(window->DrawList,
                       ImVec2{at.x + (width * 0.15F), at.y + ((size - (ImGui::GetFontSize() * kArrowScale)) * 0.5F)},
                       ImGui::GetColorU32(color), collapsed ? ImGuiDir_Right : ImGuiDir_Down, kArrowScale);
    if (hovered) {
        ImGui::SetTooltip("%s", collapsed ? "Open this section" : "Collapse this section to its title");
    }
    if (clicked) {
        collapsed = !collapsed;
        ImGui::MarkIniSettingsDirty();
    }
}

/// Begins section @p name, a dockable window, in a card (look.hpp: the panels' colour when @p panel, the logs' card
/// otherwise), draws it with @p draw, and ends it. @p draw is called every frame, with true when its content is
/// shown and false when it is not (a tab behind another, or collapsed), so that the dialogs it opens are drawn every
/// frame in the same id scope.
/// With @p fit (a section as tall as its content), it measures the content's height into @p fit (want, capped at
/// fit->share of the window's height) and whether it is docked; then (fit_sections()) a section whose height follows
/// its content has no scrollbar (a frame drawn before its new height cannot flash one), and a floating one is held to
/// that height (its width stays free).
/// With @p collapsed (a collapsible section: the Header, "Run a command", the Toolbar), an arrow at its top right
/// toggles it; while it is collapsed the section shows only its title, and @p summary after it (a line), and so it is
/// as tall as that one row.
template <typename Draw, typename Summary>
void section(const char* const name, const bool panel, SectionFit* const fit, bool* const collapsed, const Draw& draw,
             const Summary& summary) noexcept {
    // Collapsing is the section's own arrow (Dear ImGui's does nothing for a docked window).
    ImGuiWindowFlags flags{ImGuiWindowFlags_NoCollapse};
    if (fit != nullptr) {
        const bool floating{!fit->docked};
        if (floating && !fit->capped && (fit->want > 0.0F)) {
            ImGui::SetNextWindowSizeConstraints(ImVec2{0.0F, fit->want},
                                                ImVec2{std::numeric_limits<float>::max(), fit->want});
        }
        // Its node as laid out for this frame (DockSpaceOverViewport() ran): in a short window Dear ImGui may give it
        // less than it wants (the central node keeps a minimum), and then it keeps its scrollbar.
        const ImGuiWindow* const window{ImGui::FindWindowByName(name)};
        const bool room{(window == nullptr) || (window->DockNode == nullptr) ||
                        ((window->DockNode->Size.y + 0.5F) >= fit->want)};
        if ((fit->fitted || floating) && !fit->capped && room) {
            flags |= ImGuiWindowFlags_NoScrollbar;
        }
    }
    // A card on the window's background (look.hpp): the padding puts the content inside it.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme_color(ThemeColor::kBackground));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, card_padding());
    const bool shown{ImGui::Begin(name, nullptr, flags)};
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (shown) {
        draw_card(panel ? panel_color() : logs_card_color());
    }
    const bool folded{(collapsed != nullptr) && *collapsed};
    if (shown && folded) {
        // Its title (a click opens it) and the summary.
        colored_text(dim_color(), std::string_view{name});
        if (ImGui::IsItemClicked()) {
            *collapsed = false;
            ImGui::MarkIniSettingsDirty();
        }
        ImGui::SameLine(0.0F, ImGui::GetFontSize());
        summary();
    }
    draw(shown && !folded);
    if (shown && (collapsed != nullptr)) {
        collapse_arrow(*collapsed);
    }
    if (fit != nullptr) {
        // Where it was measured: docked and laid out in its node (DockTabIsVisible is set only once Dear ImGui placed
        // it there), or floating.
        const ImGuiWindow* const window{ImGui::GetCurrentWindow()};
        const bool placed{window->DockIsActive && window->DockTabIsVisible && (window->DockNode != nullptr)};
        fit->node = placed ? window->DockNode->ID : 0U;
        fit->docked = window->DockIsActive;
        fit->measured = shown && (placed || !window->DockIsActive);
        if (fit->measured) {
            const float needed{content_height()};
            const float cap{std::max(ImGui::GetMainViewport()->WorkSize.y * fit->share, 1.0F)};
            fit->capped = needed > cap;
            fit->want = std::min(needed, cap);
        }
    }
    ImGui::End();
}

/// section() without collapsing (the logs).
template <typename Draw>
void section(const char* const name, const bool panel, SectionFit* const fit, const Draw& draw) noexcept {
    section(name, panel, fit, nullptr, draw, []() noexcept {});
}

/// Whether a job ended in a failure (it could not run, or SSH failed or was refused).
bool job_failed(const JobStatus& status) noexcept {
    return (status.state == JobState::kEnded) && ((status.message.find("fail") != std::string::npos) ||
                                                  (status.message.find("cannot") != std::string::npos) ||
                                                  (status.message.find("refused") != std::string::npos) ||
                                                  (status.message.find("not connected") != std::string::npos));
}

/// A job's state line, only when it needs attention: a failure in red; connecting, the host key question and
/// stopping in yellow. A command that runs or ended normally shows nothing (its button's tooltip tells).
void job_status_line(const JobStatus& status, const bool stopping) noexcept {
    const bool waiting{(status.state == JobState::kConnecting) || (status.state == JobState::kAskHostKey) || stopping};
    if (!job_failed(status) && !waiting) {
        return;
    }
    ImGui::PushTextWrapPos(0.0F);
    colored_text(job_failed(status) ? theme_color(ThemeColor::kError) : theme_color(ThemeColor::kWarn),
                 std::string_view{shown_text(status.message)});
    ImGui::PopTextWrapPos();
}

/// The id of the logs window of the source @p id: "###source-<id>" (its title goes before it).
std::string source_window_id(const std::uint32_t id) noexcept {
    return "###source-" + std::to_string(id);
}

/// The colour of a job's state in the lists of sources: a failure in red; connecting, the host key question and
/// stopping in yellow; running in the accent colour; ended or idle dim.
ImVec4 job_color(const JobStatus& status, const bool stopping) noexcept {
    if (job_failed(status)) {
        return theme_color(ThemeColor::kError);
    }
    if ((status.state == JobState::kConnecting) || (status.state == JobState::kAskHostKey) || stopping) {
        return theme_color(ThemeColor::kWarn);
    }
    return (status.state == JobState::kRunning) ? theme_color(ThemeColor::kAccent) : dim_color();
}

/// The last item's tooltip: the job's state ("running: ...", "ended with exit code 1", ...), when it has one.
void job_tooltip(const JobStatus& status) noexcept {
    if ((status.state != JobState::kIdle) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
        ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(shown_text(status.message).c_str());
        ImGui::EndTooltip();
    }
}

/// The question about a job's unknown host key, in the popup @p popup, opened once when @p status asks it. It waits
/// while another popup is open at this level (at the window's level: Export, Autosave, Filter out, another job's
/// question; in the server browser: a popup of its own), since OpenPopup() would close that one; the job waits for
/// the answer (open_ssh(), up to 10 minutes). It closes by itself once the job no longer asks (stopped, timed out).
/// @return 0: no answer (this frame); 1: trust once; 2: trust and remember; 3: cancel.
std::int32_t host_key_popup(const char* const popup, const JobStatus& status, bool& asked) noexcept {
    if ((status.state == JobState::kAskHostKey) && !asked && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        ImGui::OpenPopup(popup);
        asked = true;
    }
    std::int32_t answer{0};
    if (ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (status.state != JobState::kAskHostKey) {
            ImGui::CloseCurrentPopup();  // The job stopped asking: an answer now would go nowhere.
        }
        text(std::string_view{"This server is not in your known_hosts file yet. Its key:"});
        colored_text(theme_color(ThemeColor::kWarn), std::string_view{shown_text(status.key.type)});
        colored_text(theme_color(ThemeColor::kWarn), std::string_view{shown_text(status.key.fingerprint)});
        text(std::string_view{"Compare it with the server's own (ssh-keygen -lf on its host key file) before you"});
        text(std::string_view{"trust it: a different key would mean that someone is in between."});
        if (status.key.other_type_known) {
            colored_text(theme_color(ThemeColor::kError),
                         std::string_view{"known_hosts already has this host with a key of another type: a server "
                                          "that changed its keys, or another machine answering in its place."});
        }
        if (ImGui::Button("Trust and remember")) {
            answer = 2;
        }
        ImGui::SameLine();
        if (ImGui::Button("Trust once")) {
            answer = 1;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            answer = 3;
        }
        if (answer != 0) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return answer;
}

/// The width of the list button and Save/Remove after a Command field (GuiApp::draw_command_list()).
float command_list_width() noexcept {
    const ImGuiStyle& style{ImGui::GetStyle()};
    return ImGui::GetFrameHeight() + style.ItemSpacing.x + ImGui::CalcTextSize("Remove").x +
           (style.FramePadding.x * 2.0F);
}

/// @p text without the spaces and tabs at either end.
std::string trimmed_text(const std::string_view text) noexcept {
    const std::size_t first{text.find_first_not_of(" \t")};
    if (first == std::string_view::npos) {
        return std::string{};
    }
    const std::size_t last{text.find_last_not_of(" \t")};
    return std::string{text.substr(first, last - first + 1U)};
}

/// A text field with its label on the left, @p width wide (0 or less: the rest of the line).
bool labelled_input(const char* const label, const char* const id, char* const buffer, const std::size_t size,
                    const float width, const ImGuiInputTextFlags flags = ImGuiInputTextFlags_None) noexcept {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine();
    ImGui::SetNextItemWidth((width > 0.0F) ? width : -1.0F);
    return ImGui::InputText(id, buffer, size, flags);
}

/// Puts @p text into the text field @p field (cut to fit).
template <std::size_t N>
void set_field(std::array<char, N>& field, const std::string_view text) noexcept {
    field.fill(char{0});
    const std::size_t length{std::min(text.size(), N - 1U)};
    static_cast<void>(text.copy(field.data(), length));
}

/// The last item's tooltip, @p tip, also when it is disabled.
void item_tooltip(const std::string_view tip) noexcept {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        text(tip);
        ImGui::EndTooltip();
    }
}

/// Where "Edit file" keeps its copy of the server's file @p remote: "<settings folder>/edit/<n>-<name>", <n> making
/// it new and <name> the file's own name with only letters, digits, '.', '-' and '_' kept. The folder is made when
/// missing, for the user only. "" when the settings folder is not known.
std::string edit_copy_path(const std::string& remote) noexcept {
    const std::string directory{user_settings_directory()};
    if (directory.empty()) {
        return std::string{};
    }
    const std::string folder{directory + "/edit"};
    const std::filesystem::path path{std::filesystem::u8path(folder)};
    std::error_code ignored{};
    static_cast<void>(std::filesystem::create_directories(path, ignored));
    std::filesystem::permissions(path, std::filesystem::perms::owner_all, ignored);
    std::string name{};
    for (const char character : remote_file_path(std::string{}, remote)) {
        const bool safe{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
                        ((character >= '0') && (character <= '9')) || (character == '.') || (character == '-') ||
                        (character == '_')};
        name.push_back(safe ? character : '_');
    }
    const std::int64_t now{takt::MonotonicClock::now().time_since_epoch().count()};
    return folder + "/" + std::to_string(now) + "-" + (name.empty() ? std::string{"file"} : name);
}

}  // namespace

GuiApp::GuiApp(AppSettings settings) noexcept
    : settings_{std::move(settings)},
      debug_job_{settings_.format},
      settings_window_{settings_.look, settings_.format.levels} {
    // The moved-from password keeps its bytes in its small-string buffer: wiped (its whole capacity).
    wipe_password(settings.ssh);  // NOLINT(bugprone-use-after-move): only to overwrite what the move left.
    fits_[kFitHeader].share = kMaxHeaderShare;
    fits_[kFitRun].share = kMaxRunShare;
    fits_[kFitToolbar].share = kMaxToolbarShare;
    all_.init(settings_.store, settings_.format.levels, settings_.format.column_names);
    if (settings_.source.drain != nullptr) {
        static_cast<void>(add_source(SourceKind::kStart,
                                     settings_.source_name.empty() ? std::string{"source"} : settings_.source_name));
    }
    if (settings_.picture != nullptr) {
        std::vector<std::uint8_t> rgba{};
        settings_.picture->rgba(rgba);
        const Size size{settings_.picture->image_size()};
        texture_.upload(rgba, size.columns, size.rows);
    }
    can_remember_ = credential_store_available();
    const takt::Status listed{commands_.load(settings_.local_saved, settings_.ssh_saved, saved_commands_path())};
    if (!takt::is_ok(listed)) {
        settings_.error.append("error: " + commands_.path() + ": " + std::string{takt::to_string(listed)} +
                               " (its commands are not listed)\n");
    }
    help_open_ = settings_.show_help;
    about_open_ = settings_.show_about;
    settings_open_ = settings_.show_settings;
    if (settings_.show_levels) {
        settings_window_.show_levels_page();
    }
    settings_window_.set_format_file(settings_.format_file);
    if (settings_.show_format) {
        settings_window_.show_format_page();
    }
    // The settings file's fields (gui_config.hpp), shown in "Run a command".
    const auto fill = [](const std::string& text, char* const buffer, const std::size_t size) noexcept {
        const std::size_t length{std::min(text.size(), size - 1U)};
        text.copy(buffer, length);
        buffer[length] = char{0};
    };
    fill(settings_.local_command, local_command_.data(), local_command_.size());
    fill(settings_.ssh.host, host_.data(), host_.size());
    fill(settings_.ssh.user, user_.data(), user_.size());
    fill(settings_.ssh.command, ssh_command_.data(), ssh_command_.size());
    // Debug over SSH: the settings file's fields, or DebugSettings' defaults (gdb, gdbserver).
    const DebugSettings& debug{settings_.debug};
    const DebugSettings defaults{};
    fill(debug.program, debug_program_.data(), debug_program_.size());
    fill(debug.arguments, debug_arguments_.data(), debug_arguments_.size());
    fill(debug.folder, debug_folder_.data(), debug_folder_.size());
    fill(debug.gdbserver.empty() ? defaults.gdbserver : debug.gdbserver, debug_gdbserver_.data(),
         debug_gdbserver_.size());
    fill(debug.gdb.empty() ? defaults.gdb : debug.gdb, debug_gdb_.data(), debug_gdb_.size());
    fill(debug.symbols, debug_symbols_.data(), debug_symbols_.size());
    fill(debug.sysroot, debug_sysroot_.data(), debug_sysroot_.size());
    fill(settings_.debug_core, debug_core_.data(), debug_core_.size());
    fill(settings_.transfer_upload_file, upload_file_.data(), upload_file_.size());
    fill(settings_.transfer_upload_folder, upload_folder_.data(), upload_folder_.size());
    fill(settings_.transfer_download_file, download_remote_.data(), download_remote_.size());
    fill(settings_.transfer_download_to, download_local_.data(), download_local_.size());
    fill(settings_.transfer_edit_file, edit_remote_.data(), edit_remote_.size());
    profile_ = settings_.profile;  // --profile: Save writes it again.
    if (!profile_.empty()) {
        profile_note_ = "profile " + profile_ + " loaded";
    }
    debug_commands_.assign((kMaxGdbCommands * (kMaxGdbCommandBytes + 1U)) + 1U, char{0});
    std::string commands{};
    for (const std::string& command : debug.commands) {
        commands.append(command);
        commands.push_back('\n');
    }
    fill(commands, debug_commands_.data(), debug_commands_.size());
    if (settings_.ssh.port != 0U) {
        port_ = settings_.ssh.port;
    }
    select_ssh_tab_ = !settings_.ssh.host.empty() && settings_.run_commands.empty() &&
                      (settings_.local_command.empty() || settings_.ssh_connect);
    select_debug_tab_ = !settings_.debug.program.empty() && settings_.run_commands.empty() && !settings_.ssh_connect &&
                        settings_.ssh.command.empty();
    if (select_debug_tab_) {
        select_ssh_tab_ = false;
    }
    if (!settings_.ssh.password.empty()) {
        // Shown masked in the field, where it stays (for Connect and Send) until the user clears it.
        fill(settings_.ssh.password, password_.data(), password_.size());
    }
    if (settings_.ssh_connect) {
        // ssh.connect = yes: connect now, with the file's password (or the remembered one, or ssh-agent's keys).
        SshSettings connect{settings_.ssh};
        if (connect.port == 0U) {
            connect.port = 22U;
        }
        start_ssh(connect, false);
    }
    wipe_password(settings_.ssh);
    // --run, as often as given: each command a source of its own; the field shows the last one.
    for (const std::string& command : settings_.run_commands) {
        set_field(local_command_, command);
        start_local(command);
    }
    if (!settings_.autosave.path.empty()) {
        all_.start_autosave(settings_.autosave);  // --autosave: every line of every source, as All shows them.
    }
}

GuiApp::~GuiApp() {
    close_edit();  // Its copy here is removed (changes not sent back are lost).
    // The password field's text is not left in memory.
    volatile char* const bytes{password_.data()};
    for (std::size_t i{0U}; i < password_.size(); ++i) {
        bytes[i] = char{0};
    }
}

GuiApp::Source* GuiApp::add_source(const SourceKind kind, const std::string& name) noexcept {
    const bool command{(kind == SourceKind::kLocal) || (kind == SourceKind::kSsh)};
    if (command && (command_count() >= kMaxCommands)) {
        return nullptr;
    }
    std::unique_ptr<Source> source{std::make_unique<Source>()};
    source->id = next_id_;
    ++next_id_;
    source->kind = kind;
    // The name: sanitised and cut to kSourceNameCells, made unique with " (2)", " (3)", ... (bounded: there are at
    // most kMaxCommands + 2 sources, so one of the first kMaxCommands + 3 numbers is free).
    std::string base{};
    static_cast<void>(fit(shown_text(name), kSourceNameCells, base));
    source->name = base;
    for (std::size_t number{2U}; number <= (kMaxCommands + 3U); ++number) {
        const bool taken{std::any_of(
            sources_.begin(), sources_.end(),
            [&source](const std::unique_ptr<Source>& other) noexcept { return other->name == source->name; })};
        if (!taken) {
            break;
        }
        source->name = base + " (" + std::to_string(number) + ")";
    }
    if (command) {
        source->job = std::make_unique<CommandJob>(settings_.format);
    }
    source->panel.init(settings_.store, settings_.format.levels, settings_.format.column_names);
    sources_.push_back(std::move(source));
    return sources_.back().get();
}

GuiApp::Source* GuiApp::find_source(const std::uint32_t id) noexcept {
    for (const std::unique_ptr<Source>& source : sources_) {
        if (source->id == id) {
            return source.get();
        }
    }
    return nullptr;
}

std::size_t GuiApp::command_count() const noexcept {
    return static_cast<std::size_t>(
        std::count_if(sources_.begin(), sources_.end(), [](const std::unique_ptr<Source>& source) noexcept {
            return (source->kind == SourceKind::kLocal) || (source->kind == SourceKind::kSsh);
        }));
}

ViewSource GuiApp::view_source(Source& source) noexcept {
    if (source.job != nullptr) {
        return source.job->source();
    }
    return (source.kind == SourceKind::kDebug) ? debug_job_.source() : settings_.source;
}

LogPanel& GuiApp::current_panel() noexcept {
    Source* const source{find_source(current_)};
    return (source != nullptr) ? source->panel : all_;
}

void GuiApp::show_source(Source& source) noexcept {
    current_ = source.id;
    source.open = true;
    source.opened = true;
    source.focus = true;
}

void GuiApp::start_local(const std::string& command) noexcept {
    Source* const source{add_source(SourceKind::kLocal, command)};
    if (source == nullptr) {
        return;  // kMaxCommands kept: the Run button says so.
    }
    source->command = command;
    static_cast<void>(source->job->start_local(command));  // A failure shows in its status.
    if (sources_.size() >= 2U) {
        show_source(*source);
    }
}

void GuiApp::start_ssh(SshSettings& settings, const bool remember_password) noexcept {
    Source* const source{add_source(SourceKind::kSsh, settings.user + "@" + settings.host + ": " + settings.command)};
    if (source == nullptr) {
        wipe_password(settings);
        return;
    }
    static_cast<void>(source->job->start_ssh(settings, remember_password));  // Wipes the password.
    if (sources_.size() >= 2U) {
        show_source(*source);
    }
}

void GuiApp::debug_source(const std::string& program) noexcept {
    const std::string name{"gdb: " + program};
    for (const std::unique_ptr<Source>& source : sources_) {
        if (source->kind == SourceKind::kDebug) {
            std::string fitted{};
            static_cast<void>(fit(shown_text(name), kSourceNameCells, fitted));
            source->name = fitted;
            return;
        }
    }
    Source* const source{add_source(SourceKind::kDebug, name)};
    if ((source != nullptr) && (sources_.size() >= 2U)) {
        show_source(*source);
    }
}

void GuiApp::drain() noexcept {
    for (const std::unique_ptr<Source>& source : sources_) {
        if (source->job != nullptr) {
            source->job->tick();
        }
    }
    debug_job_.tick();
    upload_job_.tick();
    download_job_.tick();
    edit_job_.tick();
    browse_job_.tick();
    finish_edit_step();
    // Each source into its own panel, saved as it is drained whatever the filter shows (its autosave); each round's
    // lines also into All (and All's autosave).
    std::uint64_t dropped{0U};
    for (const std::unique_ptr<Source>& source : sources_) {
        static_cast<void>(source->panel.drain(view_source(*source), clock_, utc_offset_, &all_, source->id));
        const std::uint64_t more{source->panel.store().dropped()};
        dropped = (dropped > (UINT64_MAX - more)) ? UINT64_MAX : (dropped + more);
    }
    all_.store().set_dropped(dropped);
}

void GuiApp::frame() noexcept {
    utc_offset_ = local_utc_offset_minutes(unix_now_ms());  // Before drain(): autosave writes the times with it.
    drain();

    // The sections dock in a space over the whole window. Their places come from layout.ini (main.cpp); the
    // first start, --screenshot and Settings > Reset layout put them in the default layout.
    // The lines between docked sections take the border colour (Dear ImGui pushes it for them): the background's, so
    // that only the gaps between the cards show (one that can be dragged still lights up under the mouse).
    ImGui::PushStyleColor(ImGuiCol_Border, theme_color(ThemeColor::kBackground));
    const ImGuiID dockspace{ImGui::DockSpaceOverViewport(0U, ImGui::GetMainViewport())};
    ImGui::PopStyleColor();
    if (!layout_checked_) {
        layout_checked_ = true;
        if (ImGui::FindWindowSettingsByID(ImHashStr(kLogsWindow)) == nullptr) {
            build_layout(dockspace);
        }
        // --collapse: after layout.ini was read (the first NewFrame()), so that it wins over what the file kept.
        if (settings_.collapse_given) {
            sections_collapsed() = settings_.collapse;
            ImGui::MarkIniSettingsDirty();
        }
    }
    if (settings_window_.take_layout_reset()) {
        sections_collapsed().fill(false);  // Every section open again, in its first place.
        ImGui::MarkIniSettingsDirty();
        build_layout(dockspace);
        debugger_window_.reset_layout();
    }
    // Help (F1) and Settings (Ctrl+,), also from the menu of the title bar's icon on Windows (title_icon.hpp), as
    // About is (and from Help).
    if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) {
        help_open_ = !help_open_;
    }
    const ImGuiIO& io{ImGui::GetIO()};
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Comma, false)) {
        settings_open_ = !settings_open_;
    }
    const TitleRequest request{take_title_request()};
    if (request == TitleRequest::kHelp) {
        help_open_ = true;
    } else if (request == TitleRequest::kSettings) {
        settings_open_ = true;
    } else if (request == TitleRequest::kAbout) {
        about_open_ = true;
        about_window_.focus();
    } else {
        // Nothing asked from the title bar.
    }
    SectionsCollapsed& collapsed{sections_collapsed()};
    section(
        kHeaderWindow, true, &fits_[kFitHeader], &collapsed[kFitHeader],
        [this](const bool shown) noexcept {
            if (shown) {
                const ImVec2 room{ImGui::GetContentRegionAvail()};
                draw_header(room.x, header_room(room.y));
            }
        },
        [this]() noexcept { current_panel().draw_counts(); });  // Collapsed: the counts on its title row.
    draw_run_panel();
    section(
        kToolbarWindow, true, &fits_[kFitToolbar], &collapsed[kFitToolbar],
        [this](const bool shown) noexcept {
            if (shown) {
                draw_toolbar();
            }
        },
        [this]() noexcept {
            const Source* const source{find_source(current_)};
            colored_text(dim_color(), (source != nullptr) ? std::string_view{source->name} : std::string_view{"All"});
        });
    section(kLogsWindow, false, nullptr, [this](const bool shown) noexcept {
        logs_node_ = ImGui::GetWindowDockID();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            current_ = 0U;  // The Header and the Toolbar show All.
        }
        if (shown) {
            // Each source's name, for the tooltip that tells where a line of All came from.
            source_labels_.clear();
            for (const std::unique_ptr<Source>& source : sources_) {
                source_labels_.push_back(SourceLabel{source->id, std::string_view{source->name}});
            }
            all_.draw_logs(utc_offset_, &source_labels_);
        }
    });
    draw_source_windows();
    if (draw_help(help_open_)) {
        about_open_ = true;
        about_window_.focus();
    }
    settings_window_.draw(settings_open_);
    about_window_.draw(about_open_);
    if (debugger_open_ && debug_job_.interactive()) {
        // Stop, or closing the window, ends the debugging run (gdb here, gdbserver and the program there).
        if (debugger_window_.draw(debugger_open_, debug_job_.session())) {
            debug_job_.stop();
        }
    }
    // Every window is drawn: the Header, "Run a command" and the Toolbar get the heights their content needed, for
    // the next frame.
    fit_sections(dockspace);
    // Levels applied in Settings: the store routes its lines again, the commands read with them from their next
    // start. (tail's reader keeps the levels it started with; the store still routes its lines.)
    LevelSet levels{};
    if (settings_window_.take_levels_change(levels)) {
        apply_levels(levels);
    }
    std::string format_text{};
    bool no_format{false};
    if (settings_window_.take_format_change(format_text, no_format)) {
        apply_format(format_text, no_format);
    }
}

void GuiApp::apply_format(const std::string& text, const bool none) noexcept {
    // Read with the levels in use (Settings checked it with the same ones; a refusal now changes nothing).
    LineFormat format{};
    format.levels = settings_.format.levels;
    std::size_t line{0U};
    if (!none && !takt::is_ok(parse_line_format(text, format, line, settings_.format.levels))) {
        return;
    }
    // The commands started from now on read their lines with it (each CommandJob keeps the format it was made with);
    // the logs show its columns.
    settings_.format = format;
    all_.store().set_columns(format.column_names);
    for (const std::unique_ptr<Source>& source : sources_) {
        source->panel.store().set_columns(format.column_names);
    }
}

void GuiApp::apply_levels(const LevelSet& levels) noexcept {
    settings_.format.levels = levels;  // The commands started from now on.
    all_.set_levels(levels);
    for (const std::unique_ptr<Source>& source : sources_) {
        source->panel.set_levels(levels);
        if (source->job != nullptr) {
            source->job->set_levels(levels);
        }
    }
    debug_job_.set_levels(levels);
}

bool GuiApp::take_font_change(std::string& path, std::uint32_t& size) noexcept {
    return settings_window_.take_font_change(path, size);
}

GuiApp::BannerBox GuiApp::banner_box(const float width) const noexcept {
    const MonoFont mono{};  // Measured in the font it is drawn in (draw_header()).
    const float line{ImGui::GetTextLineHeight()};
    const float row{ImGui::GetTextLineHeightWithSpacing()};
    const float character{ImGui::CalcTextSize("M").x};
    const float levels_height{row * static_cast<float>(all_.store().levels().size())};

    // The banner's parts: the text's cells, and the picture scaled to the level rows' height (less the text's
    // when the text goes under or over it).
    BannerBox box{};
    box.layout = (settings_.picture != nullptr) ? settings_.picture->layout() : BannerLayout::kRight;
    const bool has_text{!settings_.banner.lines.empty()};
    const bool stacked{has_text && (box.layout != BannerLayout::kRight)};
    if (has_text) {
        box.text = ImVec2{character * static_cast<float>(settings_.banner.columns),
                          line * static_cast<float>(settings_.banner.lines.size())};
    }
    if (!texture_.empty()) {
        const float aspect{static_cast<float>(texture_.width()) / static_cast<float>(texture_.height())};
        float picture_height{stacked ? std::max(levels_height - box.text.y, row * 2.0F) : levels_height};
        float picture_width{picture_height * aspect};
        if (picture_width > (width * kMaxPictureShare)) {
            picture_width = width * kMaxPictureShare;
            picture_height = picture_width / aspect;
        }
        box.picture = ImVec2{picture_width, picture_height};
    }
    const float part_gap{character * static_cast<float>(kBannerPartGap)};
    if ((box.picture.x > 0.0F) && has_text) {
        box.size = stacked ? ImVec2{std::max(box.picture.x, box.text.x), box.picture.y + box.text.y}
                           : ImVec2{box.picture.x + part_gap + box.text.x, std::max(box.picture.y, box.text.y)};
    } else {
        box.size = (box.picture.x > 0.0F) ? box.picture : box.text;
    }
    return box;
}

void GuiApp::build_layout(const ImGuiID dockspace) noexcept {
    const ImGuiViewport* const viewport{ImGui::GetMainViewport()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float total{std::max(viewport->WorkSize.y, 1.0F)};
    // A docked section's height besides its content: the window's padding (its tab bar is hidden).
    const float chrome{style.WindowPadding.y * 2.0F};
    const float row{ImGui::GetTextLineHeightWithSpacing()};
    float notes{0.0F};  // The error and notice lines (one row each, more when they wrap).
    notes += settings_.error.empty() ? 0.0F : row;
    notes += settings_.notice.empty() ? 0.0F : row;
    const float levels_height{row * static_cast<float>(all_.store().levels().size())};
    const BannerBox box{banner_box(viewport->WorkSize.x - (style.WindowPadding.x * 2.0F))};
    // First guesses (fit_sections() makes each as tall as its content from the next frame on): the Header beside its
    // banner, "Run a command" its tabs and one row of fields, the Toolbar one row.
    const float header{
        std::min(std::max(levels_height, box.size.y) + notes + chrome + style.ItemSpacing.y, total * kMaxHeaderShare)};
    const float run{std::min((ImGui::GetFrameHeightWithSpacing() * 2.0F) + chrome, total * kMaxRunShare)};
    const float toolbar{std::min(ImGui::GetFrameHeightWithSpacing() + chrome, total * kMaxToolbarShare)};

    ImGui::DockBuilderRemoveNode(dockspace);
    static_cast<void>(ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace));
    ImGui::DockBuilderSetNodeSize(dockspace, viewport->WorkSize);
    ImGuiID rest{dockspace};
    float left{total};
    const ImGuiID header_node{ImGui::DockBuilderSplitNode(rest, ImGuiDir_Up, header / left, nullptr, &rest)};
    left = std::max(left - header, 1.0F);
    // Each section in a node of its own: a node's tab bar can be hidden only while it holds one window.
    const ImGuiID run_node{ImGui::DockBuilderSplitNode(rest, ImGuiDir_Up, std::min(run / left, 0.5F), nullptr, &rest)};
    left = std::max(left - run, 1.0F);
    const ImGuiID toolbar_node{
        ImGui::DockBuilderSplitNode(rest, ImGuiDir_Up, std::min(toolbar / left, 0.5F), nullptr, &rest)};
    ImGui::DockBuilderDockWindow(kHeaderWindow, header_node);
    ImGui::DockBuilderDockWindow(kRunWindow, run_node);
    ImGui::DockBuilderDockWindow(kToolbarWindow, toolbar_node);
    ImGui::DockBuilderDockWindow(kLogsWindow, rest);
    // The sources' own windows, as tabs beside All (whose node then shows its tab bar again).
    for (const std::unique_ptr<Source>& source : sources_) {
        ImGui::DockBuilderDockWindow(source_window_id(source->id).c_str(), rest);
    }
    const std::array<ImGuiID, 4U> nodes{{header_node, run_node, toolbar_node, rest}};
    for (const ImGuiID node : nodes) {
        hide_tab_bar(node);
    }
    ImGui::DockBuilderFinish(dockspace);
}

namespace {

/// A dock node as fit_sections() sees it: whether its height is its content's (want) or it takes what is left (fill:
/// the logs, the central node, any other window, a section whose content needs more than its cap), and whether its
/// height is set from its want (controlled).
struct NodeFit final {
    ImGuiDockNode* node{nullptr};
    float want{0.0F};
    bool fill{true};
    bool controlled{false};
    std::size_t section{kFitWindows.size()};  ///< The fit section a leaf shows (its selected tab), if any.
};

/// The nodes of a dock tree, parents before their children, and how many there are.
struct DockNodes final {
    std::array<NodeFit, kMaxFitNodes> nodes{};
    std::size_t count{0U};

    /// The index of @p node, or count when it is not one of them.
    [[nodiscard]] std::size_t index_of(const ImGuiDockNode* const node) const noexcept {
        std::size_t index{count};
        for (std::size_t i{0U}; i < count; ++i) {
            if (nodes[i].node == node) {
                index = i;
            }
        }
        return index;
    }

    /// Whether the node at @p index is one of them and shown (a node not shown takes no room).
    [[nodiscard]] bool shown(const std::size_t index) const noexcept {
        return (index < count) && nodes[index].node->IsVisible;
    }
};

/// Puts the tree under @p root into @p tree, parents before their children.
/// @return false when it has more than kMaxFitNodes nodes (it is then left as it is).
bool collect_nodes(ImGuiDockNode* const root, DockNodes& tree) noexcept {
    std::array<ImGuiDockNode*, kMaxFitNodes> stack{};
    std::size_t top{1U};
    stack[0U] = root;
    tree.count = 0U;
    // Bounded: each round takes one node off the stack and adds it to the tree, at most kMaxFitNodes of them.
    while (top > 0U) {
        --top;
        ImGuiDockNode* const node{stack[top]};
        if ((tree.count == kMaxFitNodes) || ((top + 2U) > kMaxFitNodes)) {
            return false;
        }
        tree.nodes[tree.count] = NodeFit{};
        tree.nodes[tree.count].node = node;
        ++tree.count;
        for (ImGuiDockNode* const child : node->ChildNodes) {
            if (child != nullptr) {
                stack[top] = child;
                ++top;
            }
        }
    }
    return true;
}

/// The fit section @p window is (its place in kFitWindows), or kFitWindows.size() for any other window or none.
std::size_t fit_section(const ImGuiWindow* const window) noexcept {
    std::size_t section{kFitWindows.size()};
    for (std::size_t i{0U}; (window != nullptr) && (i < kFitWindows.size()); ++i) {
        if (window->ID == ImHashStr(kFitWindows[i])) {
            section = i;
        }
    }
    return section;
}

/// What a leaf of a dock tree wants: its section's height when it shows a section (in @p fits) that was measured in
/// this node and fits under its cap; the central node, other windows and a capped section fill.
void measure_leaf(NodeFit& leaf, const std::array<SectionFit, kFitWindows.size()>& fits) noexcept {
    const ImGuiDockNode& node{*leaf.node};
    leaf.section = node.IsCentralNode() ? kFitWindows.size() : fit_section(node.VisibleWindow);
    const bool sized{(leaf.section < fits.size()) && fits[leaf.section].measured &&
                     (fits[leaf.section].node == node.ID) && !fits[leaf.section].capped};
    leaf.fill = !sized;
    leaf.want = sized ? fits[leaf.section].want : 0.0F;
}

/// Children before their parents: what each node of @p tree wants, from what the sections in @p fits measured
/// (measure_leaf()). A split wants a height when both its shown children do: side by side the taller one's, one
/// above the other both and the separator between them; with one child shown, that child's.
void measure_nodes(DockNodes& tree, const std::array<SectionFit, kFitWindows.size()>& fits) noexcept {
    const float separator{ImGui::GetStyle().DockingSeparatorSize};
    for (std::size_t i{tree.count}; i > 0U; --i) {
        NodeFit& fit{tree.nodes[i - 1U]};
        const ImGuiDockNode& node{*fit.node};
        const std::size_t a{node.IsLeafNode() ? tree.count : tree.index_of(node.ChildNodes[0])};
        const std::size_t b{node.IsLeafNode() ? tree.count : tree.index_of(node.ChildNodes[1])};
        if (node.IsLeafNode()) {
            measure_leaf(fit, fits);
        } else if (tree.shown(a) && tree.shown(b)) {
            fit.fill = tree.nodes[a].fill || tree.nodes[b].fill;
            fit.want = (node.SplitAxis == ImGuiAxis_X) ? std::max(tree.nodes[a].want, tree.nodes[b].want)
                                                       : (tree.nodes[a].want + separator + tree.nodes[b].want);
        } else if (tree.shown(a) || tree.shown(b)) {
            const NodeFit& only{tree.nodes[tree.shown(a) ? a : b]};
            fit.fill = only.fill;
            fit.want = only.want;
        } else {
            fit.fill = true;  // Nothing shown in it.
        }
    }
}

/// Sets the height Dear ImGui gives @p node in its split (its SizeRef: kept as it is beside the central node, else
/// the split's share by the ratio of the two SizeRefs), a whole number of pixels and at least 1, when it is half a
/// pixel or more away. Whole numbers keep Dear ImGui's sizes whole: its ratio split rounds, and a fraction there could
/// leave the other child a negative height.
void set_node_height(ImGuiDockNode& node, const float height) noexcept {
    const float value{std::max(std::round(height), 1.0F)};
    if (std::fabs(node.SizeRef.y - value) >= 0.5F) {
        node.SizeRef.y = value;
    }
}

/// Gives @p sized its @p height in the split @p parent (one above the other, both shown) and @p other the rest, but
/// leaves @p other at least the minimum Dear ImGui keeps for each child (half of twice style.WindowMinSize.y, or half
/// the split): beside the central node Dear ImGui would cut the height there itself, elsewhere it splits by the ratio
/// of the two, which must not starve the other.
void set_split_heights(const ImGuiDockNode& parent, ImGuiDockNode& sized, ImGuiDockNode& other,
                       const float height) noexcept {
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float rest{std::max(parent.Size.y - style.DockingSeparatorSize, 0.0F)};
    const float minimum{std::floor(std::min(rest, style.WindowMinSize.y * 2.0F) * 0.5F)};
    const float given{std::min(height, std::max(rest - minimum, 1.0F))};
    set_node_height(sized, given);
    set_node_height(other, rest - given);
}

/// The heights of the two children of @p split, parent first: a child that wants a height while the other fills
/// gets it (and the other the rest); both wanting share the split by their wants only when the split's own height is
/// set from its want; both filling keep the user's split. Side by side, or with one child hidden, a child's height
/// is set when the split's is.
void fit_split(const NodeFit& split, NodeFit& first, NodeFit& second, const bool both_shown) noexcept {
    if (!both_shown || (split.node->SplitAxis == ImGuiAxis_X)) {
        first.controlled = split.controlled;
        second.controlled = split.controlled;
    } else if (!first.fill && !second.fill) {
        if (split.controlled) {
            set_node_height(*first.node, first.want);
            set_node_height(*second.node, second.want);
            first.controlled = true;
            second.controlled = true;
        }
    } else if (!first.fill) {
        set_split_heights(*split.node, *first.node, *second.node, first.want);
        first.controlled = true;
    } else if (!second.fill) {
        set_split_heights(*split.node, *second.node, *first.node, second.want);
        second.controlled = true;
    } else {
        // Both take what is left: the user's split stays.
    }
}

/// Whether the user can drag the edge between @p node and the node above or below it: not when its height is set
/// from its content (the edge would follow the mouse, then snap back on release); Dear ImGui then draws a plain
/// separator (ImGuiDockNodeFlags_NoResizeY: it looks at both children of a split, along the split's axis only, so
/// edges side by side stay). Set again every frame: Dear ImGui moves the flag along when nodes split and merge.
void set_resizable(ImGuiDockNode& node, const bool resizable) noexcept {
    const ImGuiDockNodeFlags flags{resizable ? (node.LocalFlags & ~ImGuiDockNodeFlags_NoResizeY)
                                             : (node.LocalFlags | ImGuiDockNodeFlags_NoResizeY)};
    if (flags != node.LocalFlags) {
        node.SetLocalFlags(flags);
    }
}

/// Sets @p leaf, a section capped for the first time, to its cap @p height once, and its sibling to the rest, when
/// it is one of two shown nodes one above the other; then its height is the user's to change.
void set_capped_height(ImGuiDockNode& leaf, const float height) noexcept {
    const ImGuiDockNode* const parent{leaf.ParentNode};
    if ((parent == nullptr) || (parent->SplitAxis != ImGuiAxis_Y)) {
        return;
    }
    ImGuiDockNode* const sibling{(parent->ChildNodes[0] == &leaf) ? parent->ChildNodes[1] : parent->ChildNodes[0]};
    if ((sibling != nullptr) && sibling->IsVisible) {
        set_split_heights(*parent, leaf, *sibling, height);
    }
}

}  // namespace

void GuiApp::fit_sections(const ImGuiID dockspace) noexcept {
    // A section capped for the first time is set to its cap once; then its height is the user's until its content
    // fits again.
    std::array<bool, kFitWindows.size()> newly_capped{};
    for (std::size_t i{0U}; i < fits_.size(); ++i) {
        SectionFit& fit{fits_[i]};
        newly_capped[i] = fit.measured && fit.capped && !fit.was_capped;
        if (fit.measured) {
            fit.was_capped = fit.capped;
        }
        fit.fitted = false;
    }
    ImGuiDockNode* const root{ImGui::DockBuilderGetNode(dockspace)};
    DockNodes tree{};
    if ((root == nullptr) || !collect_nodes(root, tree)) {
        return;
    }
    measure_nodes(tree, fits_);
    // Parents before their children: each split sets its children's heights; a leaf whose height is set from its
    // want holds a fitted section. (A node's controlled is final when it is reached: only its parent sets it.)
    for (std::size_t i{0U}; i < tree.count; ++i) {
        NodeFit& fit{tree.nodes[i]};
        ImGuiDockNode& node{*fit.node};
        set_resizable(node, !fit.controlled);
        if (!node.IsLeafNode()) {
            const std::size_t a{tree.index_of(node.ChildNodes[0])};
            const std::size_t b{tree.index_of(node.ChildNodes[1])};
            if ((a < tree.count) && (b < tree.count)) {
                fit_split(fit, tree.nodes[a], tree.nodes[b], tree.shown(a) && tree.shown(b));
            }
        } else if (fit.section < fits_.size()) {
            fits_[fit.section].fitted = fit.controlled;
            if (newly_capped[fit.section]) {
                set_capped_height(node, fits_[fit.section].want);
            }
        } else {
            // A leaf without a section of ours: it takes what is left.
        }
    }
}

float GuiApp::header_room(const float height) const noexcept {
    // Where the Header's height follows its content, it may grow to its cap: the banner is placed for that room
    // (beside or above the level rows, by the width), not for the height it has now, which is the content's own
    // (else a banner hidden once would never come back).
    const SectionFit& fit{fits_[kFitHeader]};
    const float cap{(ImGui::GetMainViewport()->WorkSize.y * fit.share) - (ImGui::GetStyle().WindowPadding.y * 2.0F)};
    const bool follows{(fit.fitted || !fit.docked) && !fit.capped};
    return follows ? std::max(cap, height) : height;
}

void GuiApp::draw_header(const float width, const float height) noexcept {
    const MonoFont mono{};  // The banner and the level rows are laid out in characters, as in the terminal.
    const float character{ImGui::CalcTextSize("M").x};
    const float levels_height{ImGui::GetTextLineHeightWithSpacing() * static_cast<float>(all_.store().levels().size())};
    const BannerBox box{banner_box(width)};
    const float banner_width{box.size.x};
    const float banner_height{box.size.y};

    // The same choice as layout() makes for the terminal, within the Header's own size: beside, above, or hidden.
    const float gap{character * static_cast<float>(kBannerGap)};
    const float room_for_header{height};
    const bool has_banner{banner_width > 0.0F};
    const bool beside{has_banner && ((banner_width + gap + (character * kMinLevelCharacters)) <= width) &&
                      (std::max(banner_height, levels_height) <= room_for_header)};
    const bool above{has_banner && !beside && (banner_width <= width) &&
                     ((banner_height + levels_height) <= room_for_header)};

    ImGui::PushTextWrapPos(0.0F);  // Long paths wrap instead of leaving the window.
    if (!settings_.error.empty()) {
        colored_text(theme_color(ThemeColor::kError), std::string_view{settings_.error});
    }
    if (!settings_.notice.empty()) {
        colored_text(dim_color(), std::string_view{settings_.notice});
    }
    ImGui::PopTextWrapPos();
    if (beside) {
        ImGui::BeginGroup();
        draw_banner(box);
        ImGui::EndGroup();
        ImGui::SameLine(0.0F, gap);
        ImGui::BeginGroup();
        current_panel().draw_levels(utc_offset_);
        ImGui::EndGroup();
    } else if (above) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ((width - banner_width) * 0.5F));
        ImGui::BeginGroup();
        draw_banner(box);
        ImGui::EndGroup();
        current_panel().draw_levels(utc_offset_);
    } else {
        current_panel().draw_levels(utc_offset_);
    }
}

void GuiApp::draw_banner(const BannerBox& box) noexcept {
    const bool has_picture{!texture_.empty() && (box.picture.x > 0.0F)};
    const bool has_text{box.text.x > 0.0F};
    if (!has_picture || !has_text) {
        if (has_picture) {
            ImGui::Image(texture_.id(), box.picture);
        } else {
            draw_banner_text();
        }
        return;
    }
    // Both: each part at its place in the banner's box (BannerLayout, as join_banners() does in the terminal).
    const float part_gap{ImGui::CalcTextSize("M").x * static_cast<float>(kBannerPartGap)};
    ImVec2 picture_at{};
    ImVec2 text_at{};
    if (box.layout == BannerLayout::kRight) {
        picture_at = ImVec2{0.0F, (box.size.y - box.picture.y) * 0.5F};
        text_at = ImVec2{box.picture.x + part_gap, (box.size.y - box.text.y) * 0.5F};
    } else if (box.layout == BannerLayout::kBelow) {
        picture_at = ImVec2{(box.size.x - box.picture.x) * 0.5F, 0.0F};
        text_at = ImVec2{(box.size.x - box.text.x) * 0.5F, box.picture.y};
    } else {
        text_at = ImVec2{(box.size.x - box.text.x) * 0.5F, 0.0F};
        picture_at = ImVec2{(box.size.x - box.picture.x) * 0.5F, box.text.y};
    }
    const ImVec2 origin{ImGui::GetCursorPos()};
    ImGui::SetCursorPos(ImVec2{origin.x + picture_at.x, origin.y + picture_at.y});
    ImGui::Image(texture_.id(), box.picture);
    ImGui::SetCursorPos(ImVec2{origin.x + text_at.x, origin.y + text_at.y});
    ImGui::BeginGroup();
    draw_banner_text();
    ImGui::EndGroup();
    // The box as one item, so that what follows is placed after the whole banner.
    ImGui::SetCursorPos(origin);
    ImGui::Dummy(box.size);
}

void GuiApp::draw_banner_text() noexcept {
    if (settings_.banner.lines.empty()) {
        return;
    }
    ImDrawList* const list{ImGui::GetWindowDrawList()};
    const int first_vertex{list->VtxBuffer.Size};
    const ImVec2 top{ImGui::GetCursorScreenPos()};
    // No spacing between the rows, so that block characters join as in the terminal.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ImGui::GetStyle().ItemSpacing.x, 0.0F});
    for (const std::string& banner_line : settings_.banner.lines) {
        text(std::string_view{banner_line});
    }
    ImGui::PopStyleVar();
    // Its ink fades from a pale accent at the top to the accent at the bottom.
    const ImVec4 accent{theme_color(ThemeColor::kAccent)};
    const ImVec4 pale{mix_colors(theme_color(ThemeColor::kText), accent, 0.3F)};
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(list, first_vertex, list->VtxBuffer.Size, top,
                                                  ImVec2{top.x, ImGui::GetItemRectMax().y}, ImGui::GetColorU32(pale),
                                                  ImGui::GetColorU32(accent));
}

void GuiApp::draw_run_panel() noexcept {
    section(
        kRunWindow, true, &fits_[kFitRun], &sections_collapsed()[kFitRun],
        [this](const bool shown) noexcept {
            if (shown) {
                draw_profile_row();
                draw_run_tabs();
            }
            // The dialogs: every frame, in the section's scope, also while it is a tab behind another or collapsed
            // (they stay open whatever is shown).
            draw_run_dialogs();
        },
        [this]() noexcept {
            // Collapsed: the profile in use and how many commands run, on its title row.
            const std::size_t running{static_cast<std::size_t>(
                std::count_if(sources_.begin(), sources_.end(), [](const std::unique_ptr<Source>& source) noexcept {
                    return (source->job != nullptr) && source->job->busy();
                }))};
            std::string summary{profile_.empty() ? std::string{} : ("profile " + profile_ + "  ")};
            summary.append(std::to_string(running) + ((running == 1U) ? " command running" : " commands running"));
            colored_text(dim_color(), std::string_view{summary});
        });
}

void GuiApp::draw_run_dialogs() noexcept {
    draw_host_key_question();
    draw_server_browser();
    draw_discard_question();
    draw_profile_dialogs();
    draw_settings_transfer_dialogs();
}

void GuiApp::draw_run_tabs() noexcept {
    if (!ImGui::BeginTabBar("run")) {
        return;
    }
    if (ImGui::BeginTabItem("On this machine")) {
        draw_local_tab();
        ImGui::EndTabItem();
    }
    const ImGuiTabItemFlags ssh_flags{select_ssh_tab_ ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None};
    select_ssh_tab_ = false;  // Only the first time: then the user's choice stays.
    if (ImGui::BeginTabItem("Over SSH", nullptr, ssh_flags)) {
        draw_ssh_tab();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("File transfer")) {
        draw_transfer_tab();
        ImGui::EndTabItem();
    }
    const ImGuiTabItemFlags debug_flags{select_debug_tab_ ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None};
    select_debug_tab_ = false;
    if (ImGui::BeginTabItem("Debug over SSH", nullptr, debug_flags)) {
        draw_debug_tab();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void GuiApp::draw_local_tab() noexcept {
    const bool full{command_count() >= kMaxCommands};
    const float label{ImGui::CalcTextSize("Command").x + ImGui::GetStyle().ItemSpacing.x};
    const float button{ImGui::CalcTextSize("Run").x + ImGui::CalcTextSize("Browse...").x +
                       (ImGui::GetStyle().FramePadding.x * 4.0F) + (ImGui::GetStyle().ItemSpacing.x * 2.0F)};
    const bool entered{labelled_input("Command", "##local-command", local_command_.data(), local_command_.size(),
                                      ImGui::GetContentRegionAvail().x - label - button - command_list_width(),
                                      ImGuiInputTextFlags_EnterReturnsTrue)};
    draw_command_list(CommandTab::kLocal, local_command_.data(), local_command_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse...##local")) {
        // The system's Open dialog: the chosen program, quoted for the shell, goes into the field; add its
        // arguments after it, then Run.
        std::string chosen{};
        const takt::Status browsed{choose_program(chosen)};
        std::string command{};
        if (takt::is_ok(browsed) && !chosen.empty() && !takt::is_ok(quote_for_shell(chosen, command))) {
            local_note_ = "cmd.exe would expand the % or ! in " + chosen + ": type the command yourself";
        } else if (takt::is_ok(browsed) && !chosen.empty()) {
            set_field(local_command_, command);
        } else if (browsed == takt::Status::kNotSupported) {
            local_note_ = "no file dialog here (install zenity or kdialog): type the program's path";
        } else {
            // Cancelled.
        }
    }
    ImGui::SameLine();
    // Each Run starts a new source, also while others run.
    ImGui::BeginDisabled(full);
    const bool run{ImGui::Button("Run##local")};
    ImGui::EndDisabled();
    item_tooltip(full ? "At most 16 commands are kept: Remove an ended one first."
                      : "Runs the command as a new source: its lines get a logs window of their own.");
    if ((run || entered) && !full && (local_command_[0] != char{0})) {
        start_local(std::string{local_command_.data()});
    }
    if (!local_note_.empty()) {
        colored_text(dim_color(), std::string_view{local_note_});
    }
    if (!list_notes_[0U].empty()) {
        colored_text(dim_color(), std::string_view{list_notes_[0U]});
    }
    draw_sources(SourceKind::kLocal);
}

void GuiApp::draw_ssh_tab() noexcept {
    const bool full{command_count() >= kMaxCommands};
    draw_server_fields("ssh");
    const float button{button_width("Connect and run") + ImGui::GetStyle().ItemSpacing.x};
    const bool entered{labelled_input("Command", "##ssh-command", ssh_command_.data(), ssh_command_.size(),
                                      ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Command").x -
                                          ImGui::GetStyle().ItemSpacing.x - command_list_width() - button,
                                      ImGuiInputTextFlags_EnterReturnsTrue)};
    draw_command_list(CommandTab::kSsh, ssh_command_.data(), ssh_command_.size());
    ImGui::SameLine();
    // Each Connect starts a new source (a connection of its own), also while others run.
    ImGui::BeginDisabled(full);
    const bool connect{ImGui::Button("Connect and run##ssh")};
    ImGui::EndDisabled();
    item_tooltip(full ? "At most 16 commands are kept: Remove an ended one first."
                      : "Connects and runs the command as a new source: its lines get a logs window of their own.");
    if ((connect || entered) && !full) {
        SshSettings settings{ssh_fields()};
        settings.command = ssh_command_.data();
        password_note_.clear();
        start_ssh(settings, remember_password_ && can_remember_);
    }
    if (!password_note_.empty()) {
        colored_text(dim_color(), std::string_view{password_note_});
    }
    if (!list_notes_[1U].empty()) {
        colored_text(dim_color(), std::string_view{list_notes_[1U]});
    }
    draw_sources(SourceKind::kSsh);
}

void GuiApp::draw_sources(const SourceKind kind) noexcept {
    std::uint32_t removed{0U};
    // Bounded: at most kMaxCommands + 2 sources.
    for (const std::unique_ptr<Source>& source : sources_) {
        if ((source->kind != kind) || (source->job == nullptr)) {
            continue;
        }
        CommandJob& job{*source->job};
        const JobStatus status{job.status()};
        const bool busy{job.busy()};
        const bool stopping{job.stopping()};
        ImGui::PushID(static_cast<int>(source->id));
        level_dot(job_color(status, stopping));
        text(std::string_view{source->name});
        job_tooltip(status);
        ImGui::SameLine();
        if (ImGui::SmallButton("Show")) {
            show_source(*source);
        }
        ImGui::SameLine();
        if (busy) {
            // Over SSH, Stop ends the command on the server first, then the connection: a few seconds at most.
            ImGui::BeginDisabled(stopping);
            if (ImGui::SmallButton(stopping ? "Stopping..." : "Stop")) {
                job.stop();
            }
            ImGui::EndDisabled();
        } else {
            if ((kind == SourceKind::kLocal) && ImGui::SmallButton("Run again")) {
                static_cast<void>(job.start_local(source->command));
            }
            if (kind == SourceKind::kLocal) {
                ImGui::SameLine();
            }
            if (ImGui::SmallButton("Remove")) {
                removed = source->id;
            }
            item_tooltip("Removes the source and its window (its lines stay in All).");
        }
        ImGui::SameLine();
        // Its state: what it ran into, or how it ended (sanitised: a server's words).
        colored_text(job_failed(status) ? theme_color(ThemeColor::kError) : dim_color(),
                     std::string_view{shown_text(status.message)});
        ImGui::PopID();
    }
    if (removed != 0U) {
        // The job ended: its destructor joins a worker that is already done.
        sources_.erase(
            std::remove_if(sources_.begin(), sources_.end(),
                           [removed](const std::unique_ptr<Source>& source) noexcept { return source->id == removed; }),
            sources_.end());
        if (current_ == removed) {
            current_ = 0U;
        }
    }
}

void GuiApp::draw_debug_tab() noexcept {
    const bool busy{debug_job_.busy()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float browse{ImGui::CalcTextSize("Browse...").x + (style.FramePadding.x * 2.0F) + style.ItemSpacing.x};
    const float half{(ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) * 0.5F};
    const auto width_after = [&style](const char* const label, const float room) noexcept {
        return room - ImGui::CalcTextSize(label).x - style.ItemSpacing.x;
    };
    ImGui::BeginDisabled(busy);
    draw_server_fields("debug");
    // On the server: the program, its arguments, its folder, gdbserver.
    static_cast<void>(labelled_input("Program", "##debug-program", debug_program_.data(), debug_program_.size(),
                                     width_after("Program", half) - browse));
    item_tooltip("The program to debug, on the server (a path; relative: to Folder, else to the home folder).");
    ImGui::SameLine();
    server_browse_button("Browse...##debug-program", BrowseTarget::kDebugProgram);
    ImGui::SameLine();
    static_cast<void>(labelled_input("Folder", "##debug-folder", debug_folder_.data(), debug_folder_.size(), 0.0F));
    item_tooltip("Where the program runs on the server; empty: the home folder.");
    static_cast<void>(labelled_input("Arguments", "##debug-arguments", debug_arguments_.data(), debug_arguments_.size(),
                                     width_after("Arguments", half)));
    item_tooltip(
        "The program's arguments, as the server's shell reads them. gdbserver before version 11 splits an\n"
        "argument that has a space in it.");
    ImGui::SameLine();
    static_cast<void>(
        labelled_input("gdbserver", "##debug-gdbserver", debug_gdbserver_.data(), debug_gdbserver_.size(), 0.0F));
    item_tooltip("How gdbserver is run on the server: its name, its path, or e.g. \"sudo -n gdbserver\".");
    // On this machine: gdb, the symbols, the sysroot.
    static_cast<void>(
        labelled_input("gdb", "##debug-gdb", debug_gdb_.data(), debug_gdb_.size(), width_after("gdb", half) - browse));
    item_tooltip("How gdb is run here: gdb, gdb-multiarch, or a cross gdb's path (quoted if it has spaces).");
    ImGui::SameLine();
    if (ImGui::Button("Browse...##debug-gdb")) {
        std::string chosen{};
        const takt::Status browsed{choose_program(chosen)};
        std::string command{};
        if (takt::is_ok(browsed) && !chosen.empty() && !takt::is_ok(quote_for_shell(chosen, command))) {
            debug_note_ = "cmd.exe would expand the % or ! in " + chosen + ": type the path yourself";
        } else if (takt::is_ok(browsed) && !chosen.empty()) {
            set_field(debug_gdb_, command);
        } else if (browsed == takt::Status::kNotSupported) {
            debug_note_ = "no file dialog here (install zenity or kdialog): type the path";
        } else {
            // Cancelled.
        }
    }
    ImGui::SameLine();
    static_cast<void>(labelled_input("Symbols", "##debug-symbols", debug_symbols_.data(), debug_symbols_.size(),
                                     width_after("Symbols", ImGui::GetContentRegionAvail().x) - browse));
    item_tooltip(
        "The program as built here, with its symbols (not stripped). Empty: gdb reads the program from the\n"
        "server. A core file needs it.");
    ImGui::SameLine();
    if (ImGui::Button("Browse...##debug-symbols")) {
        std::string chosen{};
        const takt::Status browsed{choose_file(chosen)};
        if (takt::is_ok(browsed) && !chosen.empty()) {
            set_field(debug_symbols_, chosen);
        } else if (browsed == takt::Status::kNotSupported) {
            debug_note_ = "no file dialog here (install zenity or kdialog): type the path";
        } else {
            // Cancelled.
        }
    }
    static_cast<void>(labelled_input("Sysroot", "##debug-sysroot", debug_sysroot_.data(), debug_sysroot_.size(),
                                     width_after("Sysroot", half)));
    item_tooltip(
        "A folder here with a copy of the server's libraries (its /lib, /usr/lib). Empty: gdb reads them\n"
        "from the server, which is slower.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Commands");
    ImGui::SameLine();
    ImGui::InputTextMultiline("##debug-commands", debug_commands_.data(), debug_commands_.size(),
                              ImVec2{-1.0F, ImGui::GetTextLineHeightWithSpacing() * 3.0F});
    item_tooltip(
        "gdb commands, one a line, run once gdb is connected, before the program starts\n"
        "(e.g. set substitute-path /build/dir /my/sources, or monitor ...).");
    ImGui::EndDisabled();
    const JobStatus status{debug_job_.status()};
    const std::string folder{user_settings_directory().empty() ? std::string{}
                                                               : (user_settings_directory() + "/debug")};
    if (busy) {
        const bool stopping{debug_job_.stopping()};
        ImGui::BeginDisabled(stopping);
        if (ImGui::Button(stopping ? "Stopping...##debug" : "Stop##debug")) {
            debug_job_.stop();
        }
        ImGui::EndDisabled();
        job_tooltip(status);
    } else {
        if (ImGui::Button("Run under gdb##debug")) {
            SshSettings server{ssh_fields()};
            asked_debug_host_key_ = false;
            debug_note_.clear();
            if (takt::is_ok(
                    debug_job_.start_run(server, remember_password_ && can_remember_, debug_fields(), folder))) {
                debug_source(trimmed_text(std::string_view{debug_program_.data()}));
            }
        }
        job_tooltip(status);
        if (ImGui::IsItemHovered() && (status.state == JobState::kIdle) && ImGui::BeginTooltip()) {
            ImGui::TextUnformatted(
                "Runs the program under gdbserver on the server and gdb here, joined through this\n"
                "connection; a crash stops it and its backtrace comes into the logs.");
            ImGui::EndTooltip();
        }
        ImGui::SameLine();
        if (ImGui::Button("Debug...##debug")) {
            SshSettings server{ssh_fields()};
            asked_debug_host_key_ = false;
            debug_note_.clear();
            if (takt::is_ok(
                    debug_job_.start_run(server, remember_password_ && can_remember_, debug_fields(), folder, true))) {
                debugger_window_.reset();
                debugger_open_ = true;
                debug_source(trimmed_text(std::string_view{debug_program_.data()}));
            }
        }
        if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
            ImGui::TextUnformatted(
                "Opens the Debugger: the program stops at main; then breakpoints, stepping, the\n"
                "stack, threads and variables, with the source from this machine's files.");
            ImGui::EndTooltip();
        }
    }
    draw_core_row();
    if (!debug_note_.empty()) {
        colored_text(dim_color(), std::string_view{debug_note_});
    }
    job_status_line(status, debug_job_.stopping());
}

void GuiApp::draw_core_row() noexcept {
    const bool busy{debug_job_.busy()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float buttons{ImGui::CalcTextSize("Browse...").x + ImGui::CalcTextSize("Read core file").x +
                        (style.FramePadding.x * 4.0F) + (style.ItemSpacing.x * 3.0F) +
                        ImGui::CalcTextSize("Core file").x};
    ImGui::BeginDisabled(busy);
    static_cast<void>(labelled_input("Core file", "##debug-core", debug_core_.data(), debug_core_.size(),
                                     ImGui::GetContentRegionAvail().x - buttons));
    item_tooltip("A core file on the server: copied here, then read by gdb with Symbols.");
    ImGui::SameLine();
    server_browse_button("Browse...##debug-core", BrowseTarget::kDebugCore);
    ImGui::SameLine();
    const std::string core{trimmed_text(std::string_view{debug_core_.data()})};
    ImGui::BeginDisabled(core.empty());
    if (ImGui::Button("Read core file##debug")) {
        SshSettings server{ssh_fields()};
        asked_debug_host_key_ = false;
        debug_note_.clear();
        const std::string folder{user_settings_directory().empty() ? std::string{}
                                                                   : (user_settings_directory() + "/debug")};
        if (takt::is_ok(
                debug_job_.start_core(server, remember_password_ && can_remember_, debug_fields(), core, folder))) {
            debug_source(core);
        }
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (debug_job_.copying()) {
        const FileTransfer& progress{debug_job_.progress()};
        const std::uint64_t total{progress.total.load()};
        const std::uint64_t copied{progress.copied.load()};
        const float fraction{(total > 0U) ? (static_cast<float>(copied) / static_cast<float>(total)) : 0.0F};
        const std::string label{std::to_string(copied / 1048576U) + " of " + std::to_string(total / 1048576U) + " MiB"};
        ImGui::ProgressBar(fraction, ImVec2{-1.0F, 0.0F}, label.c_str());
    }
}

DebugSettings GuiApp::debug_fields() const noexcept {
    DebugSettings debug{};
    debug.program = trimmed_text(std::string_view{debug_program_.data()});
    debug.arguments = std::string{debug_arguments_.data()};
    debug.folder = trimmed_text(std::string_view{debug_folder_.data()});
    debug.gdbserver = trimmed_text(std::string_view{debug_gdbserver_.data()});
    debug.gdb = trimmed_text(std::string_view{debug_gdb_.data()});
    debug.symbols = trimmed_text(std::string_view{debug_symbols_.data()});
    debug.sysroot = trimmed_text(std::string_view{debug_sysroot_.data()});
    // The commands: one a line ('\r' of a pasted "\r\n" taken out), empty lines left out.
    const std::string_view text{debug_commands_.data()};
    std::size_t start{0U};
    // Bounded by the text: each round takes one line.
    while (start < text.size()) {
        const std::size_t end{std::min(text.find('\n', start), text.size())};
        std::string line{trimmed_text(text.substr(start, end - start))};
        while (!line.empty() && (line.back() == '\r')) {
            line.pop_back();
        }
        if (!trimmed_text(line).empty()) {
            debug.commands.push_back(trimmed_text(line));
        }
        start = end + 1U;
    }
    return debug;
}

void GuiApp::draw_command_list(const CommandTab tab, char* const field, const std::size_t size) noexcept {
    const bool local{tab == CommandTab::kLocal};
    std::string& note{list_notes_[local ? 0U : 1U]};
    const std::vector<SavedCommand>& list{commands_.list(tab)};
    const std::string current{trimmed_text(std::string_view{field})};
    // The list: a button right of the field; choosing a command puts it into the field.
    ImGui::SameLine(0.0F, 0.0F);
    ImGui::BeginDisabled(list.empty());
    if (ImGui::BeginCombo(local ? "##local-saved" : "##ssh-saved", nullptr,
                          ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft | ImGuiComboFlags_HeightLarge)) {
        for (std::size_t i{0U}; i < list.size(); ++i) {
            // A command is the user's text: not an id ("##" in it, or two equal commands).
            const SavedCommand& entry{list[i]};
            bool hovered{false};
            if (text_selectable(static_cast<int>(i), shown_text(entry.command), entry.command == current, &hovered)) {
                const std::size_t length{std::min(entry.command.size(), size - 1U)};
                entry.command.copy(field, length);
                field[length] = char{0};
                note.clear();
            }
            if (!entry.kept && hovered && ImGui::BeginTooltip()) {
                ImGui::TextUnformatted("From the command line or the settings file (it cannot be removed here).");
                ImGui::EndTooltip();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(list.empty() ? "No saved commands yet: type one and press Save."
                                            : "Saved commands: choose one to put it into the field.");
        ImGui::EndTooltip();
    }
    // Save the field's command, or Remove it when it is one saved here.
    ImGui::SameLine();
    const SavedCommand* const entry{commands_.find(tab, current)};
    const ImVec2 size_of_button{ImGui::CalcTextSize("Remove").x + (ImGui::GetStyle().FramePadding.x * 2.0F), 0.0F};
    if ((entry != nullptr) && entry->kept) {
        if (ImGui::Button(local ? "Remove##local-saved" : "Remove##ssh-saved", size_of_button)) {
            const takt::Status removed{commands_.remove(tab, current)};
            note = takt::is_ok(removed) ? ("removed from the list (" + commands_.path() + ")")
                                        : ("could not remove it: " + std::string{takt::to_string(removed)});
        }
        return;
    }
    ImGui::BeginDisabled(current.empty() || (entry != nullptr) || commands_.path().empty());
    if (ImGui::Button(local ? "Save##local-saved" : "Save##ssh-saved", size_of_button)) {
        const takt::Status saved{commands_.save(tab, current)};
        note = takt::is_ok(saved) ? ("saved in the list (" + commands_.path() + ")")
                                  : ("could not save it: " + std::string{takt::to_string(saved)});
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        if (commands_.path().empty()) {
            ImGui::TextUnformatted("No settings folder here (APPDATA or HOME is not set): nothing can be saved.");
        } else if (entry != nullptr) {
            ImGui::TextUnformatted("In the list from the command line or the settings file.");
        } else {
            ImGui::TextUnformatted(("Adds the command to the list, kept in " + commands_.path()).c_str());
        }
        ImGui::EndTooltip();
    }
}

/// The server's fields — host, port, user, password, Remember password, Forget — shared by "Run a command" > "Over SSH"
/// and "Run a command" > "File transfer" (the same values, drawn in both); @p suffix keeps their ids apart.
void GuiApp::draw_server_fields(const std::string_view suffix) noexcept {
    const float field{ImGui::GetFontSize() * 14.0F};
    ImGui::PushID(suffix.data(), suffix.data() + suffix.size());
    static_cast<void>(labelled_input("Host", "##host", host_.data(), host_.size(), field));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Port");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0F);
    if (ImGui::InputInt("##port", &port_, 0, 0)) {
        port_ = std::clamp(port_, 1, 65535);
    }
    static_cast<void>(labelled_input("User", "##user", user_.data(), user_.size(), field));
    ImGui::SameLine();
    static_cast<void>(labelled_input("Password", "##password", password_.data(), password_.size(), field,
                                     ImGuiInputTextFlags_Password));
    if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "Kept here for Connect and the copies until you clear it.\n"
            "Empty: the remembered password, or else the keys of a running ssh-agent.");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!can_remember_);
    static_cast<void>(ImGui::Checkbox("Remember password", &remember_password_));
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(can_remember_ ? "Kept by the system's credential store after a successful login;\n"
                                               "leave the field empty next time to use it."
                                             : "No credential store here: install libsecret-tools (secret-tool).");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!can_remember_);
    if (ImGui::Button("Forget")) {
        const std::string account{credential_account(std::string_view{user_.data()}, std::string_view{host_.data()},
                                                     static_cast<std::uint16_t>(std::clamp(port_, 1, 65535)))};
        const takt::Status forgotten{forget_password(account)};
        password_note_ = takt::is_ok(forgotten) ? ("no password is remembered for " + account)
                                                : ("could not forget the password of " + account);
    }
    ImGui::EndDisabled();
    ImGui::PopID();
}

SshSettings GuiApp::ssh_fields() noexcept {
    SshSettings settings{};
    settings.host = host_.data();
    settings.port = static_cast<std::uint16_t>(std::clamp(port_, 1, 65535));
    settings.user = user_.data();
    // The field keeps the password until the user clears it (or the window closes); the jobs wipe their copies
    // once they have logged in.
    settings.password = password_.data();
    return settings;
}

void GuiApp::draw_transfer_tab() noexcept {
    ImGui::BeginDisabled(upload_job_.busy() || download_job_.busy() || edit_job_.busy());
    draw_server_fields("copy");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted("The same server fields as Over SSH.");
        ImGui::EndTooltip();
    }
    if (ImGui::BeginTabBar("copy")) {
        if (ImGui::BeginTabItem("Upload")) {
            draw_upload_tab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Download")) {
            draw_download_tab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Edit file")) {
            draw_edit_tab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if (!copy_note_.empty()) {
        colored_text(dim_color(), std::string_view{copy_note_});
    }
    if (!password_note_.empty()) {
        colored_text(dim_color(), std::string_view{password_note_});
    }
}

void GuiApp::draw_upload_tab() noexcept {
    const bool busy{upload_job_.busy()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float browse{ImGui::CalcTextSize("Browse...").x + (style.FramePadding.x * 2.0F) + style.ItemSpacing.x};
    ImGui::BeginDisabled(busy);
    static_cast<void>(labelled_input(
        "File", "##upload-file", upload_file_.data(), upload_file_.size(),
        ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("File").x - style.ItemSpacing.x - browse));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted("The file on this machine to copy to the server.");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    if (ImGui::Button("Browse...##upload")) {
        std::string chosen{};
        const takt::Status browsed{choose_file(chosen)};
        if (takt::is_ok(browsed) && !chosen.empty()) {
            upload_file_.fill(char{0});
            chosen.copy(upload_file_.data(), std::min(chosen.size(), upload_file_.size() - 1U));
            copy_note_.clear();
        } else if (browsed == takt::Status::kNotSupported) {
            copy_note_ = "no file dialog here (install zenity or kdialog): type the file's path";
        } else {
            // Cancelled.
        }
    }
    const bool entered{labelled_input("To folder", "##upload-folder", upload_folder_.data(), upload_folder_.size(),
                                      ImGui::GetFontSize() * 20.0F, ImGuiInputTextFlags_EnterReturnsTrue)};
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "A folder on the server; empty: your home folder.\n"
            "The file keeps its name there, and replaces a file of that name.");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    server_browse_button("Browse...##upload-folder", BrowseTarget::kUploadFolder);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const std::string remote{remote_file_path(std::string{upload_folder_.data()}, std::string{upload_file_.data()})};
    if (busy) {
        const bool stopping{upload_job_.stopping()};
        ImGui::BeginDisabled(stopping);
        if (ImGui::Button(stopping ? "Cancelling...##upload" : "Cancel##upload")) {
            upload_job_.stop();
        }
        ImGui::EndDisabled();
    } else {
        ImGui::BeginDisabled(upload_file_[0] == char{0});
        const bool send{ImGui::Button("Upload")};
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
            const std::string where{std::string{user_.data()} + "@" + std::string{host_.data()} + ":" + remote};
            ImGui::TextUnformatted(upload_file_[0] == char{0} ? "Choose a file first."
                                                              : ("Copies it by SCP to " + where).c_str());
            ImGui::EndTooltip();
        }
        if ((send || entered) && (upload_file_[0] != char{0})) {
            SshSettings settings{ssh_fields()};
            asked_upload_host_key_ = false;
            copy_note_.clear();
            static_cast<void>(upload_job_.start(CopyDirection::kUpload, settings, remember_password_ && can_remember_,
                                                std::string{upload_file_.data()}, remote, 0U));
        }
    }
    draw_copy_progress(upload_job_);
}

void GuiApp::draw_download_tab() noexcept {
    const bool busy{download_job_.busy()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float browse{ImGui::CalcTextSize("Browse...").x + (style.FramePadding.x * 2.0F) + style.ItemSpacing.x};
    const float label{ImGui::CalcTextSize("Server file").x + style.ItemSpacing.x};
    ImGui::BeginDisabled(busy);
    const bool entered{labelled_input("Server file", "##download-remote", download_remote_.data(),
                                      download_remote_.size(), ImGui::GetContentRegionAvail().x - label - browse,
                                      ImGuiInputTextFlags_EnterReturnsTrue)};
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted("The file's path on the server; a relative path is from your home folder.");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    server_browse_button("Browse...##download-remote", BrowseTarget::kDownloadFile);
    const std::string remote{download_remote_.data()};
    const std::string name{remote_file_path(std::string{}, remote)};  // The part after its last '/'.
    static_cast<void>(labelled_input(
        "Save as", "##download-local", download_local_.data(), download_local_.size(),
        ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Save as").x - style.ItemSpacing.x - browse));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(
            "Where to save it on this machine (a file of that name is replaced);\n"
            "empty: its own name, in logwerk's working folder.");
        ImGui::EndTooltip();
    }
    ImGui::SameLine();
    if (ImGui::Button("Browse...##download")) {
        std::string chosen{};
        const takt::Status browsed{choose_save_file(name, chosen)};
        if (takt::is_ok(browsed) && !chosen.empty()) {
            download_local_.fill(char{0});
            chosen.copy(download_local_.data(), std::min(chosen.size(), download_local_.size() - 1U));
            copy_note_.clear();
        } else if (browsed == takt::Status::kNotSupported) {
            copy_note_ = "no file dialog here (install zenity or kdialog): type where to save it";
        } else if (!takt::is_ok(browsed)) {
            copy_note_ = "the Save dialog could not open (" + std::string{takt::to_string(browsed)} + ")";
        } else {
            // Cancelled.
        }
    }
    ImGui::EndDisabled();
    const std::string local{(download_local_[0] == char{0}) ? name : std::string{download_local_.data()}};
    if (busy) {
        const bool stopping{download_job_.stopping()};
        ImGui::BeginDisabled(stopping);
        if (ImGui::Button(stopping ? "Cancelling...##download" : "Cancel##download")) {
            download_job_.stop();
        }
        ImGui::EndDisabled();
    } else {
        ImGui::BeginDisabled(name.empty());
        const bool fetch{ImGui::Button("Download")};
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
            const std::string where{std::string{user_.data()} + "@" + std::string{host_.data()} + ":" + remote};
            ImGui::TextUnformatted(name.empty() ? "Type the file's path on the server first."
                                                : ("Copies " + where + " by SCP to " + local).c_str());
            ImGui::EndTooltip();
        }
        if ((fetch || entered) && !name.empty()) {
            SshSettings settings{ssh_fields()};
            asked_download_host_key_ = false;
            copy_note_.clear();
            static_cast<void>(download_job_.start(CopyDirection::kDownload, settings,
                                                  remember_password_ && can_remember_, local, remote, 0U));
        }
    }
    draw_copy_progress(download_job_);
}

void GuiApp::draw_copy_progress(const FileCopyJob& job) noexcept {
    // The bar while the bytes go, and after: the bytes copied, the file's size and the speed.
    const JobStatus status{job.status()};
    const CopyProgress progress{job.progress()};
    if (progress.copying || ((status.state == JobState::kEnded) && (progress.seconds > 0.0))) {
        const double fraction{(progress.total > 0U)
                                  ? (static_cast<double>(progress.copied) / static_cast<double>(progress.total))
                                  : (progress.copying ? 0.0 : 1.0)};
        std::string overlay{format_bytes(progress.copied) + " of " + format_bytes(progress.total) + "  (" +
                            std::to_string(takt::saturating_round<std::int32_t>(fraction * 100.0)) + "%)"};
        if (progress.seconds > 0.2) {
            const double speed{static_cast<double>(progress.copied) / progress.seconds};
            overlay.append("  ");
            overlay.append(format_bytes(takt::saturating_round<std::uint64_t>(speed)));
            overlay.append("/s");
        }
        ImGui::ProgressBar(static_cast<float>(fraction), ImVec2{-1.0F, 0.0F}, overlay.c_str());
    }
    if (status.state == JobState::kEnded) {
        ImGui::PushTextWrapPos(0.0F);
        colored_text(job_failed(status) ? theme_color(ThemeColor::kError) : dim_color(),
                     std::string_view{shown_text(status.message)});
        ImGui::PopTextWrapPos();
    } else {
        job_status_line(status, job.stopping());
    }
}

void GuiApp::draw_edit_tab() noexcept {
    if (!edit_file_.empty()) {
        draw_edit_file();
        return;
    }
    const bool busy{edit_job_.busy()};
    const ImGuiStyle& style{ImGui::GetStyle()};
    const float buttons{button_width("Browse...") + button_width("Cancel") + (style.ItemSpacing.x * 2.0F)};
    const float label{ImGui::CalcTextSize("Server file").x + style.ItemSpacing.x};
    ImGui::BeginDisabled(busy);
    const bool entered{labelled_input("Server file", "##edit-remote", edit_remote_.data(), edit_remote_.size(),
                                      ImGui::GetContentRegionAvail().x - label - buttons,
                                      ImGuiInputTextFlags_EnterReturnsTrue)};
    item_tooltip(
        "A text file on the server (UTF-8, at most 1 MB); a relative path is from your home folder.\n"
        "Open copies it here to edit; Send back then replaces the server's file with your text.");
    ImGui::SameLine();
    server_browse_button("Browse...##edit-remote", BrowseTarget::kEditFile);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const std::string remote{trimmed_text(std::string_view{edit_remote_.data()})};
    if (busy) {
        const bool stopping{edit_job_.stopping()};
        ImGui::BeginDisabled(stopping);
        if (ImGui::Button(stopping ? "Cancelling...##edit" : "Cancel##edit")) {
            edit_job_.stop();
        }
        ImGui::EndDisabled();
    } else {
        const bool valid{valid_remote_path(remote)};
        ImGui::BeginDisabled(!valid);
        const bool clicked{ImGui::Button("Open##edit")};
        ImGui::EndDisabled();
        item_tooltip(valid ? ("Copies " + std::string{user_.data()} + "@" + std::string{host_.data()} + ":" + remote +
                              " here and opens it to edit.")
                           : std::string{"Type the file's path on the server, or Browse..."});
        if ((clicked || entered) && valid) {
            SshSettings server{ssh_fields()};
            open_edit_copy(server, remote);
            clear_password(server);
        }
    }
    draw_copy_progress(edit_job_);
    if (!edit_note_.empty()) {
        ImGui::PushTextWrapPos(0.0F);
        colored_text(edit_note_error_ ? theme_color(ThemeColor::kError) : dim_color(), std::string_view{edit_note_});
        ImGui::PopTextWrapPos();
    }
}

void GuiApp::draw_edit_file() noexcept {
    const bool busy{edit_job_.busy()};
    const bool sending{busy && (edit_step_ == EditStep::kSending)};
    const std::string where{edit_server_.user + "@" + edit_server_.host + ":" + edit_file_};
    // Send back, Reload and Close, then what is edited.
    ImGui::BeginDisabled(busy);
    const bool send{ImGui::Button("Send back")};
    item_tooltip("Replaces " + shown_text(where) +
                 " with this text (Ctrl+S in the editor).\n"
                 "The file keeps its permissions there; its line ends (" +
                 std::string{edit_format_.crlf ? "CRLF" : "LF"} + ") are kept.");
    ImGui::SameLine();
    const bool reload{ImGui::Button("Reload")};
    item_tooltip("Copies the server's file again (what you changed here is lost).");
    ImGui::SameLine();
    const bool close{ImGui::Button("Close##edit")};
    item_tooltip("Stops editing; the copy here is removed.");
    ImGui::SameLine();
    draw_open_with();
    ImGui::EndDisabled();
    if (busy && !sending) {
        // Reloading: it can be cancelled (the text stays as it is).
        ImGui::SameLine();
        if (ImGui::Button("Cancel##edit-reload")) {
            edit_job_.stop();
        }
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    text(std::string_view{shown_text(where)});
    ImGui::SameLine();
    colored_text(edit_changed_ ? theme_color(ThemeColor::kWarn) : dim_color(),
                 edit_changed_ ? std::string_view{"changed, not sent back yet"} : std::string_view{"as on the server"});
    if (close || reload) {
        if (edit_changed_) {
            discard_ = close ? Discard::kClose : Discard::kReload;
            discard_asked_ = false;
        } else if (close) {
            close_edit();
            return;
        } else {
            open_edit_copy(edit_server_, edit_file_);
        }
    }
    if (send) {
        send_edit_copy();
    }
    // The editor: its text can grow to kMaxEditBytes; while it is sent or reloaded, it is only read.
    const float height{(ImGui::GetTextLineHeight() * 18.0F) + (ImGui::GetStyle().FramePadding.y * 2.0F)};
    ImGuiInputTextFlags flags{ImGuiInputTextFlags_AllowTabInput};
    if (busy) {
        flags |= ImGuiInputTextFlags_ReadOnly;
    }
    watch_edit_copy();  // What another editor ("Open with") saved, before the text is drawn.
    if (ImGui::InputTextMultiline("##edit-text", edit_text_.data(), edit_text_.size(), ImVec2{-1.0F, height}, flags)) {
        edit_changed_ = true;
    }
    edit_text_active_ = ImGui::IsItemActive();
    const ImGuiIO& io{ImGui::GetIO()};
    if (ImGui::IsItemActive() && !busy && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        send_edit_copy();
    }
    // The job's bar and line while it copies, and its line when it failed; a copy that worked says so in the note
    // (its own line would name the copy here, not the server's file).
    if (busy || !takt::is_ok(edit_job_.result())) {
        draw_copy_progress(edit_job_);
    }
    if (!edit_note_.empty()) {
        ImGui::PushTextWrapPos(0.0F);
        colored_text(edit_note_error_ ? theme_color(ThemeColor::kError) : dim_color(), std::string_view{edit_note_});
        ImGui::PopTextWrapPos();
    }
}

void GuiApp::open_edit_copy(const SshSettings& server, const std::string& remote) noexcept {
    edit_note_.clear();
    edit_note_error_ = false;
    const std::string copy{edit_copy_path(remote)};
    if (copy.empty()) {
        edit_note_ = "no settings folder here (APPDATA or HOME is not set): nowhere to keep the copy";
        edit_note_error_ = true;
        return;
    }
    SshSettings settings{server};
    settings.password = password_.data();
    asked_edit_host_key_ = false;
    const takt::Status started{edit_job_.start(CopyDirection::kDownload, settings, remember_password_ && can_remember_,
                                               copy, remote, kMaxEditBytes)};
    if (takt::is_ok(started)) {
        edit_step_ = EditStep::kOpening;
        edit_opening_ = remote;
        edit_opening_copy_ = copy;
        edit_opening_server_ = server;
        clear_password(edit_opening_server_);
    }
}

void GuiApp::finish_edit_step() noexcept {
    if ((edit_step_ == EditStep::kNone) || edit_job_.busy()) {
        return;
    }
    const EditStep step{edit_step_};
    edit_step_ = EditStep::kNone;
    const takt::Status result{edit_job_.result()};
    if (step == EditStep::kSending) {
        if (takt::is_ok(result)) {
            edit_changed_ = false;  // The text could not change while it was sent (the editor was read-only).
            const TimeOfDayText now{format_time_of_day(unix_now_ms(), utc_offset_)};
            edit_note_ = "sent back at " + std::string{now.data(), 8U} + ": " +
                         shown_text(edit_server_.user + "@" + edit_server_.host + ":" + edit_file_) + " has your text";
        }
        return;  // A failure: the job's line says why.
    }
    if (!takt::is_ok(result)) {
        return;  // Nothing was saved here (receive_file() removes its .part); the job's line says why.
    }
    // The copy has come: its text into the editor.
    std::vector<char> bytes(kMaxEditBytes + 1U);
    const takt::Result<std::size_t> read{
        takt::read_text_file(edit_opening_copy_.c_str(), takt::Span<char>{bytes.data(), bytes.size()})};
    std::string text_of_file{};
    EditFormat format{};
    takt::Status status{read.status()};
    if (read.has_value()) {
        status = to_edit_text(std::string_view{bytes.data(), read.value()}, text_of_file, format);
    }
    if (!takt::is_ok(status)) {
        const std::string name{shown_text(remote_file_path(std::string{}, edit_opening_))};
        edit_note_ = (status == takt::Status::kInvalidArgument)
                         ? (name + " is not text (UTF-8), so it is not edited here")
                         : ("cannot read the copy " + edit_opening_copy_ + ": " + std::string{takt::to_string(status)});
        edit_note_error_ = true;
        static_cast<void>(takt::remove_file(edit_opening_copy_.c_str()));
        return;
    }
    if (!edit_copy_.empty() && (edit_copy_ != edit_opening_copy_)) {
        static_cast<void>(takt::remove_file(edit_copy_.c_str()));  // Reloaded: the old copy goes.
    }
    edit_text_.assign(kMaxEditBytes + 1U, char{0});
    static_cast<void>(text_of_file.copy(edit_text_.data(), text_of_file.size()));
    edit_file_ = edit_opening_;
    edit_copy_ = edit_opening_copy_;
    edit_server_ = edit_opening_server_;
    edit_format_ = format;
    edit_changed_ = false;
    edit_note_.clear();
    edit_note_error_ = false;
    // A new copy: the other editor, if one had the old copy, does not have this one.
    if (!edit_external_.empty()) {
        edit_note_ = "reloaded into a new copy: Open with again to edit it in " + shown_text(edit_external_);
        edit_external_.clear();
    }
    edit_copy_bytes_.assign(bytes.data(), read.value());
}

void GuiApp::send_edit_copy() noexcept {
    if (edit_file_.empty() || edit_job_.busy()) {
        return;
    }
    edit_note_.clear();
    edit_note_error_ = false;
    take_external_edits();  // What another editor saved since it was last looked at (it wins over this text).
    const std::string bytes{from_edit_text(std::string_view{edit_text_.data()}, edit_format_)};
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as the file functions take them.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> contents{reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
    const takt::Status written{takt::write_file(edit_copy_.c_str(), contents, 0x180U)};
    if (!takt::is_ok(written)) {
        edit_note_ = "cannot write the copy " + edit_copy_ + ": " + std::string{takt::to_string(written)};
        edit_note_error_ = true;
        return;
    }
    edit_copy_bytes_ = bytes;  // Not a save of the other editor.
    // To the server it came from, whatever the fields say now (the password: the field's).
    SshSettings settings{edit_server_};
    settings.password = password_.data();
    asked_edit_host_key_ = false;
    if (takt::is_ok(edit_job_.start(CopyDirection::kUpload, settings, remember_password_ && can_remember_, edit_copy_,
                                    edit_file_, 0U))) {
        edit_step_ = EditStep::kSending;
    }
}

void GuiApp::close_edit() noexcept {
    if (!edit_copy_.empty()) {
        static_cast<void>(takt::remove_file(edit_copy_.c_str()));
    }
    edit_file_.clear();
    edit_copy_.clear();
    edit_server_ = SshSettings{};
    edit_text_.clear();
    edit_text_.shrink_to_fit();
    edit_format_ = EditFormat{};
    edit_changed_ = false;
    edit_external_.clear();
    edit_copy_bytes_.clear();
}

void GuiApp::draw_discard_question() noexcept {
    constexpr const char* kPopup{"Discard changes?"};
    if ((discard_ != Discard::kNone) && !discard_asked_) {
        ImGui::OpenPopup(kPopup);
        discard_asked_ = true;
    }
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const bool reload{discard_ == Discard::kReload};
    text(std::string_view{"Your changes to " + shown_text(edit_file_) + " have not been sent back to the server."});
    text(reload ? std::string_view{"Reload copies the server's file again, and they are lost."}
                : std::string_view{"Close forgets them."});
    bool answered{false};
    if (ImGui::Button(reload ? "Reload and lose them" : "Close and lose them")) {
        answered = true;
        if (reload) {
            open_edit_copy(edit_server_, edit_file_);
        } else {
            close_edit();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep editing")) {
        answered = true;
    }
    if (answered || edit_file_.empty()) {
        discard_ = Discard::kNone;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void GuiApp::server_browse_button(const char* const label, const BrowseTarget target) noexcept {
    const bool supported{ssh_supported()};
    ImGui::BeginDisabled(!supported);
    if (ImGui::Button(label)) {
        open_server_browser(target);
    }
    ImGui::EndDisabled();
    if (!supported) {
        item_tooltip("This build of logwerk has no SSH.");
    } else {
        item_tooltip((target == BrowseTarget::kUploadFolder)
                         ? "Lists the server's folders (by SFTP, when the server has it) to choose one."
                         : "Lists the server's folders (by SFTP, when the server has it) to choose the file.");
    }
}

void GuiApp::open_server_browser(const BrowseTarget target) noexcept {
    browse_target_ = target;
    std::string start{};
    if (target == BrowseTarget::kUploadFolder) {
        start = trimmed_text(std::string_view{upload_folder_.data()});
    } else if (target == BrowseTarget::kDownloadFile) {
        start = remote_parent(trimmed_text(std::string_view{download_remote_.data()}));
    } else if (target == BrowseTarget::kDebugProgram) {
        start = remote_parent(trimmed_text(std::string_view{debug_program_.data()}));
    } else if (target == BrowseTarget::kDebugCore) {
        start = remote_parent(trimmed_text(std::string_view{debug_core_.data()}));
    } else {
        start = remote_parent(trimmed_text(std::string_view{edit_remote_.data()}));
    }
    browse_folder_ = RemoteFolder{};
    browse_selected_.clear();
    set_field(browse_path_, start);
    request_listing(start);
    browse_opening_ = true;
}

void GuiApp::request_listing(const std::string& path) noexcept {
    browse_request_ = path;
    browse_requested_ = true;
}

void GuiApp::choose_server_path(const std::string& path) noexcept {
    if (browse_target_ == BrowseTarget::kUploadFolder) {
        set_field(upload_folder_, path);
    } else if (browse_target_ == BrowseTarget::kDownloadFile) {
        set_field(download_remote_, path);
    } else if (browse_target_ == BrowseTarget::kDebugProgram) {
        set_field(debug_program_, path);
    } else if (browse_target_ == BrowseTarget::kDebugCore) {
        set_field(debug_core_, path);
    } else {
        set_field(edit_remote_, path);
    }
}

void GuiApp::draw_server_browser() noexcept {
    constexpr const char* kPopup{"Browse the server"};
    if (browse_opening_) {
        ImGui::OpenPopup(kPopup);
        browse_opening_ = false;
    }
    // A listing asked while the job was busy goes as soon as it is free.
    if (browse_requested_ && !browse_job_.busy()) {
        browse_requested_ = false;
        SshSettings settings{ssh_fields()};
        asked_browse_host_key_ = false;
        static_cast<void>(browse_job_.list(settings, remember_password_ && can_remember_, browse_request_));
    }
    RemoteFolder fresh{};
    if (browse_job_.take_folder(fresh)) {
        browse_folder_ = std::move(fresh);
        set_field(browse_path_, browse_folder_.path);
        browse_selected_.clear();
    }
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const JobStatus status{browse_job_.status()};
    const bool busy{browse_job_.busy() || browse_requested_};
    const std::int32_t answer{host_key_popup("Unknown host key##browse", status, asked_browse_host_key_)};
    if (answer != 0) {
        browse_job_.answer_host_key(answer != 3, answer == 2);
    }
    const bool folders_only{browse_target_ == BrowseTarget::kUploadFolder};
    const std::string server{(host_[0] == char{0})
                                 ? std::string{"The server"}
                                 : shown_text(std::string{user_.data()} + "@" + std::string{host_.data()})};
    text(std::string_view{server + (folders_only ? ": choose the folder to copy into" : ": choose the file")});
    // Up, Home, Refresh, and the folder's path (Enter lists the one typed).
    const std::string current{browse_folder_.path};
    const std::string typed{trimmed_text(std::string_view{browse_path_.data()})};
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Up")) {
        request_listing(remote_parent(current.empty() ? typed : current));
    }
    ImGui::SameLine();
    if (ImGui::Button("Home")) {
        request_listing(std::string{});
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        request_listing(typed);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 26.0F);
    if (ImGui::InputText("##browse-path", browse_path_.data(), browse_path_.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue)) {
        request_listing(typed);
    }
    item_tooltip("A folder of the server; Enter lists it.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    static_cast<void>(ImGui::Checkbox("Hidden", &browse_hidden_));
    item_tooltip("Also the names that begin with a dot.");
    bool close{draw_browser_entries()};
    // How it went: connecting and listing in yellow, a failure in red, else what the folder has.
    const takt::Status result{browse_job_.result()};
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 44.0F);
    if (busy) {
        colored_text(theme_color(ThemeColor::kWarn), std::string_view{shown_text(status.message)});
    } else if (!takt::is_ok(result) && (status.state == JobState::kEnded)) {
        colored_text(theme_color(ThemeColor::kError), std::string_view{shown_text(status.message)});
    } else {
        // What the list shows (browse_shown_, made by draw_browser_entries()), and how many are hidden.
        std::size_t folders{0U};
        for (const std::size_t index : browse_shown_) {
            folders += browse_folder_.entries[index].folder ? 1U : 0U;
        }
        std::string summary{std::to_string(folders) + " folders, " + std::to_string(browse_shown_.size() - folders) +
                            " files"};
        if (browse_shown_.size() < browse_folder_.entries.size()) {
            summary.append(" (" + std::to_string(browse_folder_.entries.size() - browse_shown_.size()) + " hidden)");
        }
        if (browse_folder_.more) {
            summary.append(" (only the first " + std::to_string(kMaxRemoteEntries) + " are listed)");
        }
        colored_text(dim_color(), std::string_view{summary});
    }
    ImGui::PopTextWrapPos();
    // What Choose takes: a file chosen in the list; for a folder, the one chosen or else the one shown.
    const RemoteEntry* selected{nullptr};
    for (const RemoteEntry& entry : browse_folder_.entries) {
        if ((selected == nullptr) && (entry.name == browse_selected_)) {
            selected = &entry;
        }
    }
    std::string chosen{};
    if (folders_only) {
        chosen = ((selected != nullptr) && selected->folder) ? join_remote_path(current, selected->name) : current;
    } else if ((selected != nullptr) && !selected->folder) {
        chosen = join_remote_path(current, selected->name);
    } else {
        // No file chosen yet.
    }
    if (!folders_only && (selected != nullptr) && selected->folder) {
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Open folder")) {
            request_listing(join_remote_path(current, selected->name));
        }
        ImGui::EndDisabled();
    } else {
        ImGui::BeginDisabled(busy || chosen.empty());
        if (ImGui::Button(folders_only ? "Choose this folder" : "Choose")) {
            choose_server_path(chosen);
            close = true;
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel##browse")) {
        close = true;
    }
    if (!chosen.empty()) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        colored_text(dim_color(), std::string_view{shown_text(chosen)});
    }
    if (close) {
        browse_requested_ = false;
        browse_job_.disconnect();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

bool GuiApp::draw_browser_entries() noexcept {
    const bool folders_only{browse_target_ == BrowseTarget::kUploadFolder};
    browse_shown_.clear();
    for (std::size_t i{0U}; i < browse_folder_.entries.size(); ++i) {
        const std::string& name{browse_folder_.entries[i].name};
        if (browse_hidden_ || name.empty() || (name[0U] != '.')) {
            browse_shown_.push_back(i);
        }
    }
    const float font{ImGui::GetFontSize()};
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                     ImGuiTableFlags_SizingFixedFit};
    bool chosen{false};
    std::string open_folder{};
    if (ImGui::BeginTable("##server-entries", 3, kFlags,
                          ImVec2{font * 44.0F, ImGui::GetTextLineHeightWithSpacing() * 16.0F})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, font * 5.5F);
        ImGui::TableSetupColumn("Modified", ImGuiTableColumnFlags_WidthFixed, font * 8.5F);
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper{};
        clipper.Begin(static_cast<int>(browse_shown_.size()));
        // Bounded: the clipper's steps cover the shown entries once.
        while (clipper.Step()) {
            for (int row{clipper.DisplayStart}; row < clipper.DisplayEnd; ++row) {
                const RemoteEntry& entry{browse_folder_.entries[browse_shown_[static_cast<std::size_t>(row)]]};
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                // The name is drawn over an empty Selectable, so that "##" in a name is shown, not taken for an id.
                const ImVec2 at{ImGui::GetCursorScreenPos()};
                ImGui::PushID(row);
                ImGui::BeginDisabled(folders_only && !entry.folder);
                if (ImGui::Selectable("##entry", entry.name == browse_selected_,
                                      ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                    browse_selected_ = entry.name;
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        if (entry.folder) {
                            open_folder = join_remote_path(browse_folder_.path, entry.name);
                        } else {
                            choose_server_path(join_remote_path(browse_folder_.path, entry.name));
                            chosen = true;
                        }
                    }
                }
                std::string name{shown_text(entry.name)};
                if (entry.folder) {
                    name.push_back('/');
                }
                if (entry.link) {
                    name.append(" @");
                }
                // GetColorU32() applies the style's alpha, which BeginDisabled() lowers.
                const ImVec4 color{entry.folder ? theme_color(ThemeColor::kAccent) : theme_color(ThemeColor::kText)};
                ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(color), name.data(),
                                                    name.data() + name.size());
                ImGui::EndDisabled();
                ImGui::PopID();
                ImGui::TableNextColumn();
                if (!entry.folder) {
                    right_aligned_text(format_bytes(entry.size));
                }
                ImGui::TableNextColumn();
                if (entry.modified >= 0) {
                    const DateTimeText time{format_date_time(entry.modified * 1000, utc_offset_)};
                    text(std::string_view{time.data(), 16U});  // "YYYY-MM-DD HH:MM"
                }
            }
        }
        ImGui::EndTable();
    }
    if (!open_folder.empty()) {
        request_listing(open_folder);
    }
    return chosen;
}

void GuiApp::draw_host_key_question() noexcept {
    // Each SSH command's connection asks on its own (one question at a time: host_key_popup() waits for an open one).
    for (const std::unique_ptr<Source>& source : sources_) {
        if ((source->kind == SourceKind::kSsh) && (source->job != nullptr)) {
            const std::string popup{"Unknown host key##ssh-" + std::to_string(source->id)};
            const std::int32_t asked{host_key_popup(popup.c_str(), source->job->status(), source->asked_host_key)};
            if (asked != 0) {
                source->job->answer_host_key(asked != 3, asked == 2);
            }
        }
    }
    std::int32_t answer{host_key_popup("Unknown host key##upload", upload_job_.status(), asked_upload_host_key_)};
    if (answer != 0) {
        upload_job_.answer_host_key(answer != 3, answer == 2);
    }
    answer = host_key_popup("Unknown host key##download", download_job_.status(), asked_download_host_key_);
    if (answer != 0) {
        download_job_.answer_host_key(answer != 3, answer == 2);
    }
    answer = host_key_popup("Unknown host key##edit", edit_job_.status(), asked_edit_host_key_);
    if (answer != 0) {
        edit_job_.answer_host_key(answer != 3, answer == 2);
    }
    answer = host_key_popup("Unknown host key##debug", debug_job_.status(), asked_debug_host_key_);
    if (answer != 0) {
        debug_job_.answer_host_key(answer != 3, answer == 2);
    }
    // The server browser's question is asked inside its own dialog (draw_server_browser()).
}

takt::Status GuiApp::export_shown(const std::string& path) noexcept {
    return all_.export_shown(path, utc_offset_);  // --export: what All shows.
}

void GuiApp::draw_toolbar() noexcept {
    bool first{true};
    draw_source_list(first);
    current_panel().draw_toolbar(first, utc_offset_);
}

void GuiApp::draw_source_list(bool& first) noexcept {
    const Source* const current{find_source(current_)};
    if ((sources_.size() < 2U) && (current == nullptr)) {
        return;  // One source: All is it.
    }
    const float width{ImGui::GetFontSize() * kSourceListFonts};
    continue_line(width, first);
    ImGui::SetNextItemWidth(width);
    const std::string shown{(current != nullptr) ? current->name : std::string{"All"}};
    if (ImGui::BeginCombo("##source", shown.c_str())) {
        if (text_selectable(0, "All", current == nullptr, nullptr)) {
            current_ = 0U;
            ImGui::SetWindowFocus(kLogsWindow);
        }
        // Bounded: at most kMaxCommands + 2 sources.
        for (std::size_t i{0U}; i < sources_.size(); ++i) {
            Source& source{*sources_[i]};
            if (text_selectable(static_cast<int>(i + 1U), std::string_view{source.name}, source.id == current_,
                                nullptr)) {
                show_source(source);
            }
        }
        ImGui::EndCombo();
    }
    item_tooltip("The source the header and these controls show: All, or one source (its own logs window).");
}

void GuiApp::draw_source_windows() noexcept {
    // Once there are two sources, each gets its own logs window the first time (later only the user closes and
    // opens it: its X, Show, the Source list).
    for (const std::unique_ptr<Source>& source : sources_) {
        if ((sources_.size() >= 2U) && !source->opened) {
            source->open = true;
            source->opened = true;
        }
    }
    for (const std::unique_ptr<Source>& source : sources_) {
        if (!source->open) {
            continue;
        }
        // At first a tab beside All (the user can drag it anywhere).
        if (logs_node_ != 0U) {
            ImGui::SetNextWindowDockID(logs_node_, ImGuiCond_Once);
        }
        if (source->focus) {
            ImGui::SetNextWindowFocus();
            source->focus = false;
        }
        const std::string title{source->name + source_window_id(source->id)};
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme_color(ThemeColor::kBackground));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, card_padding());
        const bool shown{ImGui::Begin(title.c_str(), &source->open, ImGuiWindowFlags_None)};
        decorate_title_bar();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (shown) {
            draw_card(logs_card_color());
        }
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            current_ = source->id;  // The Header and the Toolbar follow it.
        }
        if (shown) {
            // Its state and counts on one line, so that windows side by side each tell their own.
            const bool debug{source->kind == SourceKind::kDebug};
            if ((source->job != nullptr) || debug) {
                const JobStatus status{debug ? debug_job_.status() : source->job->status()};
                level_dot(job_color(status, debug ? debug_job_.stopping() : source->job->stopping()));
                colored_text(dim_color(), std::string_view{shown_text(status.message)});
                ImGui::SameLine();
                colored_text(dim_color(), "|");
                ImGui::SameLine();
            }
            source->panel.draw_counts();
            source->panel.draw_logs(utc_offset_);
        }
        ImGui::End();
        if (!source->open && (current_ == source->id)) {
            current_ = 0U;
        }
    }
}

}  // namespace logw::gui
