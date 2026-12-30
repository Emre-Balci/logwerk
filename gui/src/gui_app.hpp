/// @file gui_app.hpp
/// @brief logwerk-gui's window: the same two parts as logwerk. The **header** stays on top — the banner
///        (text, or the picture itself) and one row per level with its count, the time of its latest record and
///        its message. Below it a toolbar (levels on or off, a search, follow, clear) and the **logs**, newest at
///        the bottom. Each section (Header, Run a command, Toolbar, Logs) is a window of its own in a dock space
///        over the whole window: it can be moved, tabbed with another, split off or floated, and the places are
///        kept between starts (layout.ini in the settings folder; Settings > Reset layout puts them back). The
///        Header follows its own size: the banner sits beside the level rows when there is room, above them when
///        the section is narrow, and is hidden when it is short.
///
///        **Several sources** (the user's request, 2026-12-03): the start-up source (demo, tail), any number of
///        commands (on this machine and over SSH, up to kMaxCommands at once) and the debugging run each keep their
///        own lines (a LogPanel). The Logs section, "All", shows every source's lines together; once there are two
///        sources each also has a logs window of its own (its counts on top), docked as a tab beside "All" at
///        first. The Header and the Toolbar show the source whose logs window had the focus last (or the one chosen
///        in the Toolbar's Source list): its counts, its filter, its Export and Autosave.

#ifndef LOGW_GUI_GUI_APP_HPP
#define LOGW_GUI_GUI_APP_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "about.hpp"
#include "command_job.hpp"
#include "debug_job.hpp"
#include "debugger_window.hpp"
#include "file_copy_job.hpp"
#include "imgui.h"
#include "log_panel.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/export.hpp"
#include "logw/log/line_format.hpp"
#include "logw/log/store.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/edit_text.hpp"
#include "logw/terminal/editors.hpp"
#include "logw/terminal/gdb.hpp"
#include "logw/terminal/gui_config.hpp"
#include "logw/terminal/picture.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/settings_bundle.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/terminal/view.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/log_view.hpp"
#include "logw/view/theme.hpp"
#include "remote_browse_job.hpp"
#include "saved_commands.hpp"
#include "settings_window.hpp"
#include "texture.hpp"

namespace logw::gui {

struct AppSettings final {
    StoreConfig store{};
    Banner banner{};                        ///< A text banner; empty for none. With a picture: drawn with it.
    const PictureBanner* picture{nullptr};  ///< A picture banner (outlives the app; its layout() places the
                                            ///< text), or nullptr.
    ViewSource source{};                    ///< What is drained every frame (no drain function: none).
    std::string source_name{};              ///< Its name in the window ("demo", the file's name).
    LineFormat format{};                    ///< The format file, for the commands run from the window.
    std::string format_file{};              ///< Its file ("" for none): Settings > Format edits it.
    /// --run (as often as given): commands started on this machine when the window opens, each a source.
    std::vector<std::string> run_commands{};
    std::string profile{};       ///< --profile: the profile loaded into the fields at start ("" none).
    bool collapse_given{false};  ///< --collapse was given: collapse replaces layout.ini's.
    SectionsCollapsed collapse{{false, false, false}};  ///< --collapse: the sections collapsed at start.
    std::string error{};                                ///< Shown in the header when not empty (a bad option, a file).
    std::string notice{};  ///< Shown in the header, dim (where the settings came from, a warning).
    // From the settings file (gui_config.hpp): the fields of "Run a command", and whether to start them.
    std::string local_command{};  ///< Shown in "On this machine" (--run, when given, also starts it).
    SshSettings ssh{};            ///< Shown in "Over SSH" (the password in its field, masked).
    bool ssh_connect{false};      ///< Connect and run ssh.command when the window opens.
    DebugSettings debug{};        ///< Shown in "Debug over SSH" (the settings file's debug.* keys).
    std::string debug_core{};     ///< Shown in "Debug over SSH" > Core file.
    // Shown in "File transfer" (the settings file's transfer.* keys).
    std::string transfer_upload_file{};
    std::string transfer_upload_folder{};
    std::string transfer_download_file{};
    std::string transfer_download_to{};
    std::string transfer_edit_file{};
    bool show_help{false};      ///< --help: open the Help window at start.
    bool show_settings{false};  ///< --settings: open the Settings window at start.
    bool show_about{false};     ///< --about: open the About window at start.
    bool show_levels{false};    ///< --settings=levels: on its Levels page.
    bool show_format{false};    ///< --settings=format: on its Format page.
    Appearance look{};          ///< The look at start (theme colours, font), for Settings.
    AutoSaveConfig autosave{};  ///< --autosave: started when the window opens (no path: not).
    /// The Command fields' lists at start (saved_commands.hpp): the command line's, then the settings file's.
    std::vector<std::string> local_saved{};
    std::vector<std::string> ssh_saved{};
};

/// Most commands (on this machine and over SSH) the window keeps at once, running or ended: Remove makes room.
inline constexpr std::size_t kMaxCommands{16U};

/// A section that is as tall as its content (the Header, "Run a command", the Toolbar; GuiApp::fit_sections()): what
/// it measured in its last frame, and what the last fit made of it.
struct SectionFit final {
    float share{1.0F};       ///< Its cap: at most this share of the window's height (more content scrolls).
    float want{0.0F};        ///< The height its content needs, window padding and tab bar included, at most the cap.
    bool measured{false};    ///< It was drawn in this frame (not a tab hidden behind another): want is this frame's.
    bool capped{false};      ///< Its content needs more than the cap: its height is the user's (from the cap on).
    bool was_capped{false};  ///< capped in the frame before (the frame it becomes capped, it is set to the cap).
    bool fitted{false};      ///< Its dock node's height follows want (it is docked above or below other sections).
    bool docked{true};       ///< It was docked in its last frame (else it floats, and its height is held to want).
    /// The dock node it was drawn in, laid out as that node's selected window (0: not; e.g. the frame a new layout is
    /// made, when it is not placed in its node yet): want counts for that node only.
    ImGuiID node{0U};
};

/// Needs a current OpenGL context for its whole life (the picture's texture).
class GuiApp final {
public:
    explicit GuiApp(AppSettings settings) noexcept;
    /// Writes what autosave has gathered (AutoSave::stop()).
    ~GuiApp();
    GuiApp(const GuiApp&) = delete;
    GuiApp(GuiApp&&) = delete;
    GuiApp& operator=(const GuiApp&) = delete;
    GuiApp& operator=(GuiApp&&) = delete;

    /// Drains the source, then draws one frame over the whole window (between ImGui::NewFrame() and Render()).
    void frame() noexcept;

    /// Whether Settings changed the font; if so its file (empty: the system's default) and size. main() rebuilds
    /// the font atlas between frames.
    [[nodiscard]] bool take_font_change(std::string& path, std::uint32_t& size) noexcept;

    /// Writes the lines the logs pane shows to @p path: .csv when the name ends in ".csv", .txt otherwise
    /// (export_to_file(), log/export.hpp). For `--export`.
    [[nodiscard]] takt::Status export_shown(const std::string& path) noexcept;

private:
    enum class SourceKind : std::uint8_t {
        kStart,  ///< The start-up source: demo or tail (settings_.source).
        kLocal,  ///< A command on this machine.
        kSsh,    ///< A command over SSH.
        kDebug,  ///< The debugging run (debug_job_): gdbserver's program and gdb's lines.
    };
    /// One source of lines: its own panel, and its own logs window once there are two sources.
    struct Source final {
        std::uint32_t id{0U};  ///< Its window's id ("###source-<id>"), never reused in a run.
        SourceKind kind{SourceKind::kStart};
        std::string name{};                 ///< Shown in its window's tab and the lists (sanitised, cut).
        std::string command{};              ///< kLocal: the command, for Run again.
        std::unique_ptr<CommandJob> job{};  ///< kLocal and kSsh.
        LogPanel panel{};
        bool open{false};    ///< Its logs window is shown.
        bool opened{false};  ///< It was opened once (then only the user closes and opens it).
        bool focus{false};   ///< Bring its window to the front in the next frame.
        bool asked_host_key{false};
    };

    void drain() noexcept;
    /// A new source of @p kind named after @p name (made unique), its panel ready; nullptr when kMaxCommands
    /// commands are kept already (kLocal, kSsh).
    [[nodiscard]] Source* add_source(SourceKind kind, const std::string& name) noexcept;
    [[nodiscard]] Source* find_source(std::uint32_t id) noexcept;
    [[nodiscard]] std::size_t command_count() const noexcept;
    /// What @p source drains (its job's inbox, the start-up source, the debugging run).
    [[nodiscard]] ViewSource view_source(Source& source) noexcept;
    /// The panel the Header and the Toolbar show: the current source's, else All's.
    [[nodiscard]] LogPanel& current_panel() noexcept;
    /// Makes @p source current and brings its logs window to the front (opening it).
    void show_source(Source& source) noexcept;
    /// Starts @p command on this machine as a new source (a failure to start shows in its status).
    void start_local(const std::string& command) noexcept;
    /// Connects to @p settings and runs its command as a new source; its password is wiped.
    void start_ssh(SshSettings& settings, bool remember_password) noexcept;
    /// The debugging run's source, made when missing, named after @p program.
    void debug_source(const std::string& program) noexcept;
    /// The list of the sources of @p kind under a tab of "Run a command": each with its state, Show, Stop (or Run
    /// again) and Remove.
    void draw_sources(SourceKind kind) noexcept;
    /// The Toolbar's Source list: All, then every source.
    void draw_source_list(bool& first) noexcept;
    /// The sources' own logs windows.
    void draw_source_windows() noexcept;
    /// Levels applied in Settings: every panel routes its lines again, the commands read with them from their next
    /// start.
    void apply_levels(const LevelSet& levels) noexcept;
    /// A format applied in Settings (@p text, a format file's; or @p none: every line guessed): the commands started
    /// from now on read their lines with it, and every panel shows its columns.
    void apply_format(const std::string& text, bool none) noexcept;
    /// The height the Header's banner is placed for, given the @p height it has: its cap when its height follows its
    /// content (fitted, or floating), else @p height.
    [[nodiscard]] float header_room(float height) const noexcept;
    void draw_header(float width, float height) noexcept;
    /// The banner's parts and where they go: the picture and the text, each 0 × 0 when it is not drawn.
    struct BannerBox final {
        ImVec2 picture{};
        ImVec2 text{};
        ImVec2 size{};  ///< The whole banner.
        BannerLayout layout{BannerLayout::kRight};
    };
    /// The banner's parts for a header @p width wide.
    [[nodiscard]] BannerBox banner_box(float width) const noexcept;
    /// Puts the sections in their first places (the default layout) in @p dockspace, each in a row of its own with
    /// its tab bar hidden: the Header, "Run a command", the Toolbar, and the Logs filling the rest. Their heights
    /// here are first guesses: fit_sections() makes them as tall as their content from the next frame on.
    void build_layout(ImGuiID dockspace) noexcept;
    /// Makes the Header, "Run a command" and the Toolbar as tall as their content (fits_, measured as they were drawn
    /// this frame), in the dock tree of @p dockspace, for the next frame: a section docked above or below others gets
    /// its height (its node's SizeRef), and the space they leave goes to the sections that fill (the logs). Where a
    /// section's height is not its own (beside the logs, in the central node), it is left alone; a section whose
    /// content needs more than its cap is set to the cap once, and the user can then resize it.
    void fit_sections(ImGuiID dockspace) noexcept;
    void draw_banner(const BannerBox& box) noexcept;
    void draw_banner_text() noexcept;
    void draw_toolbar() noexcept;
    void draw_run_panel() noexcept;
    /// The dialogs of "Run a command" (host key questions, the server's folders, discarding edits): in its scope, every
    /// frame, also while it is collapsed.
    void draw_run_dialogs() noexcept;
    // Profiles: every field of "Run a command" (On this machine, Over SSH, File transfer, Debug over SSH) saved
    // together under a name, as "<settings folder>/profiles/<name>.conf" in the settings file's syntax, never with the
    // password (gui_profiles.cpp).
    /// Lists the profile files again (at most kMaxProfiles, sorted).
    void refresh_profiles() noexcept;
    /// The fields as a profile (this machine's paths made absolute).
    [[nodiscard]] GuiConfig profile_from_fields() const noexcept;
    /// Puts @p profile into every field (an empty one clears its field; the password field is cleared: it belongs to
    /// the server of the fields before).
    void fields_from_profile(const GuiConfig& profile) noexcept;
    void load_profile(const std::string& name) noexcept;
    void save_profile(const std::string& name) noexcept;
    void remove_profile(const std::string& name) noexcept;
    /// The row over the tabs: the Profile list (choosing one loads it), Save, Save as..., Remove.
    void draw_profile_row() noexcept;
    /// The Profile list of draw_profile_row(): choosing a profile loads it.
    void draw_profile_list() noexcept;
    /// Save as's and Remove's dialogs (draw_run_dialogs()).
    void draw_profile_dialogs() noexcept;
    // Export... and Import... of the Profile row (gui_settings_export.cpp): every setting of the settings folder in one
    // file (settings_bundle.hpp), to take to another machine.
    /// The two buttons.
    void draw_settings_transfer_buttons() noexcept;
    /// Their dialogs (draw_run_dialogs()).
    void draw_settings_transfer_dialogs() noexcept;
    /// Counts what the settings folder holds and opens the Export dialog.
    void open_export_dialog() noexcept;
    /// Asks where (the system's Save dialog), then export_settings_to().
    void export_settings() noexcept;
    /// Collects the parts ticked (the layout from Dear ImGui's memory) and writes them as one file, @p path.
    void export_settings_to(const std::string& path) noexcept;
    /// Asks for a file (the system's Open dialog), then read_import_file().
    void open_import_dialog() noexcept;
    /// Reads and checks the file @p path, and opens the Import dialog (or says why not, in the Profile row).
    void read_import_file(const std::string& path) noexcept;
    /// Writes the parts ticked into the settings folder and reloads what is read when used (profiles, saved commands,
    /// editors); an imported layout stops Dear ImGui from writing its own at exit.
    void import_settings() noexcept;
    void draw_run_tabs() noexcept;
    void draw_local_tab() noexcept;
    void draw_ssh_tab() noexcept;
    void draw_debug_tab() noexcept;
    void draw_core_row() noexcept;
    [[nodiscard]] DebugSettings debug_fields() const noexcept;
    void draw_server_fields(std::string_view suffix) noexcept;
    void draw_transfer_tab() noexcept;
    void draw_upload_tab() noexcept;
    void draw_download_tab() noexcept;
    void draw_edit_tab() noexcept;
    void draw_edit_file() noexcept;
    static void draw_copy_progress(const FileCopyJob& job) noexcept;
    // "Browse..." of the server's side (File transfer): what the chosen path goes into.
    enum class BrowseTarget : std::uint8_t {
        kUploadFolder,  ///< Upload's "To folder": a folder.
        kDownloadFile,  ///< Download's "Server file": a file.
        kEditFile,      ///< Edit file's "Server file": a file.
        kDebugProgram,  ///< Debug over SSH's "Program": a file.
        kDebugCore,     ///< Debug over SSH's "Core file": a file.
    };
    void server_browse_button(const char* label, BrowseTarget target) noexcept;
    void open_server_browser(BrowseTarget target) noexcept;
    void request_listing(const std::string& path) noexcept;
    void draw_server_browser() noexcept;
    [[nodiscard]] bool draw_browser_entries() noexcept;
    void choose_server_path(const std::string& path) noexcept;
    // "Edit file": the server's file copied here, edited in the window, and sent back over it.
    void open_edit_copy(const SshSettings& server, const std::string& remote) noexcept;
    void finish_edit_step() noexcept;
    void send_edit_copy() noexcept;
    void close_edit() noexcept;
    void draw_discard_question() noexcept;
    // "Open with" of Edit file (gui_open_with.cpp): the copy here opened in another editor, whose saves come back.
    void draw_open_with() noexcept;
    void draw_open_with_menu() noexcept;
    void open_edit_with(const std::string& program) noexcept;
    void watch_edit_copy() noexcept;
    void take_external_edits() noexcept;
    void save_editors() noexcept;
    void draw_command_list(CommandTab tab, char* field, std::size_t size) noexcept;
    [[nodiscard]] SshSettings ssh_fields() noexcept;
    void draw_host_key_question() noexcept;

    AppSettings settings_;
    WallClock clock_{WallClock::now()};
    Texture texture_{};
    std::int32_t utc_offset_{0};

    // The sources: each with its own panel; All gets every line too. current_ is the id of the source the Header and
    // the Toolbar show, 0 for All.
    std::vector<std::unique_ptr<Source>> sources_{};
    LogPanel all_{};
    std::uint32_t current_{0U};
    std::uint32_t next_id_{1U};
    std::vector<SourceLabel> source_labels_{};  // The sources' names for All's tooltip, filled each frame.
    ImGuiID logs_node_{0U};                     // The dock node of All's window: new sources' windows are docked there.
    // The sections that are as tall as their content: the Header, "Run a command", the Toolbar (kFitHeader, ...).
    std::array<SectionFit, 3U> fits_{};

    // "Run a command": the fields; each Run or Connect starts a new source (a CommandJob with its own inbox).
    std::array<char, kMaxCommandBytes + 1U> local_command_{};
    std::array<char, kMaxHostBytes + 1U> host_{};
    std::int32_t port_{22};
    std::array<char, kMaxUserBytes + 1U> user_{};
    std::array<char, kMaxPasswordBytes + 1U> password_{};
    std::array<char, kMaxCommandBytes + 1U> ssh_command_{};
    // "Debug over SSH": the program under gdbserver on the server of the fields above, gdb here; or a
    // core file copied here and read by gdb.
    DebugJob debug_job_;
    std::array<char, kMaxDebugPathBytes + 1U> debug_program_{};
    std::array<char, kMaxDebugArgumentsBytes + 1U> debug_arguments_{};
    std::array<char, kMaxDebugPathBytes + 1U> debug_folder_{};
    std::array<char, kMaxDebugToolBytes + 1U> debug_gdbserver_{};
    std::array<char, kMaxDebugToolBytes + 1U> debug_gdb_{};
    std::array<char, kMaxDebugPathBytes + 1U> debug_symbols_{};
    std::array<char, kMaxDebugPathBytes + 1U> debug_sysroot_{};
    std::vector<char> debug_commands_{};  // One a line: kMaxGdbCommands * (kMaxGdbCommandBytes + 1) + 1 bytes.
    std::array<char, kMaxRemotePathBytes + 1U> debug_core_{};
    bool asked_debug_host_key_{false};
    std::string debug_note_{};  // Why a Browse... did nothing.
    DebuggerWindow debugger_window_{};
    bool debugger_open_{false};
    // "File transfer": Upload and Download, each with its own job (so both can run), on the server of the fields above.
    FileCopyJob upload_job_{};
    std::array<char, 4096U> upload_file_{};                       // This machine's file.
    std::array<char, kMaxRemotePathBytes + 1U> upload_folder_{};  // The folder on the server.
    bool asked_upload_host_key_{false};
    FileCopyJob download_job_{};
    std::array<char, kMaxRemotePathBytes + 1U> download_remote_{};  // The server's file.
    std::array<char, 4096U> download_local_{};                      // Where it is saved here.
    bool asked_download_host_key_{false};
    std::string copy_note_{};  // Why Browse did nothing.
    // The server's folders (Browse... of its side), listed by SFTP in a dialog, for the field of browse_target_.
    RemoteBrowseJob browse_job_{};
    BrowseTarget browse_target_{BrowseTarget::kDownloadFile};
    RemoteFolder browse_folder_{};                              // The folder shown.
    std::array<char, kMaxRemotePathBytes + 1U> browse_path_{};  // The dialog's folder field.
    std::string browse_request_{};                              // The folder to list once the job is free.
    bool browse_requested_{false};
    std::string browse_selected_{};  // The name chosen in the list.
    bool browse_hidden_{false};      // Show the names that begin with '.'.
    bool browse_opening_{false};     // Open the dialog this frame.
    bool asked_browse_host_key_{false};
    std::vector<std::size_t> browse_shown_{};  // The entries the list shows (hidden ones out).
    // "Edit file": the server's file, copied to edit_copy_ (Open), edited in edit_text_, written back to the copy
    // and sent over the server's file (Send back). Its server is kept from Open on (edit_server_, no password).
    enum class EditStep : std::uint8_t {
        kNone,
        kOpening,  ///< The server's file is being copied here.
        kSending,  ///< The edited copy is being sent back.
    };
    enum class Discard : std::uint8_t {
        kNone,
        kClose,   ///< Close asked with changes not sent.
        kReload,  ///< Reload asked with changes not sent.
    };
    FileCopyJob edit_job_{};
    bool asked_edit_host_key_{false};
    std::array<char, kMaxRemotePathBytes + 1U> edit_remote_{};  // The field: the server's file to open.
    EditStep edit_step_{EditStep::kNone};
    std::string edit_opening_{};  // The server's file being copied here (kOpening).
    std::string edit_opening_copy_{};
    SshSettings edit_opening_server_{};
    std::string edit_file_{};        // The server's file being edited; "" when none is open.
    std::string edit_copy_{};        // Its copy on this machine.
    SshSettings edit_server_{};      // Its server: host, port, user.
    std::vector<char> edit_text_{};  // The editor's text, kMaxEditBytes + 1 bytes while a file is open.
    EditFormat edit_format_{};
    bool edit_changed_{false};  // Edited since it was opened or last sent back.
    std::string edit_note_{};   // What Open or Send back found (not text, the copy not written, ...).
    bool edit_note_error_{false};
    Discard discard_{Discard::kNone};
    bool discard_asked_{false};
    // "Open with": the editors chosen (editors.conf), and the editor the open copy is in.
    EditorList editors_{};
    bool editors_loaded_{false};
    bool editor_make_default_{false};  // Menu's "Make it the default": the editor chosen next becomes it.
    std::string edit_external_{};      // The editor's name while the copy is open in one; "" when not.
    std::string edit_copy_bytes_{};    // The copy's bytes as last written or taken: a save there differs.
    double edit_watched_at_{0.0};      // When the copy was last read (ImGui's time, seconds).
    bool edit_text_active_{false};     // The editor here was being typed in (last frame): not replaced now.
    bool select_ssh_tab_{false};       // Open "Run a command" on "Over SSH" (an SSH host given, nothing run here).
    bool select_debug_tab_{false};     // Open it on "Debug over SSH" (a program to debug given, nothing else started).
    bool layout_checked_{false};       // Whether the first frame looked for a saved layout (else build_layout()).
    bool help_open_{false};
    bool about_open_{false};
    AboutWindow about_window_{};
    bool settings_open_{false};
    SettingsWindow settings_window_;
    bool remember_password_{false};
    bool can_remember_{false};                  // credential_store_available(), asked once (on Linux it runs a shell).
    std::string password_note_{};               // What "Forget" did.
    std::string local_note_{};                  // Why Browse... could not open a dialog.
    CommandLists commands_{};                   // The Command fields' lists (saved_commands.hpp).
    std::array<std::string, 2U> list_notes_{};  // What Save or Remove did, per tab (CommandTab).
    // Profiles (gui_profiles.cpp).
    std::vector<std::string> profiles_{};  // Their names, sorted.
    bool profiles_listed_{false};          // refresh_profiles() ran.
    std::string profile_{};                // The one loaded or saved last ("" for none): Save writes it.
    std::array<char, kMaxProfileNameBytes + 1U> profile_name_{};  // Save as's field.
    std::string profile_note_{};                                  // What Load, Save, Remove, Export or Import did.
    bool profile_note_error_{false};
    // Export and Import (gui_settings_export.cpp).
    SettingsParts export_parts_{kAllSettingsParts};                  // Ticked in the Export dialog.
    std::array<std::size_t, kSettingsPartCount> export_counts_{};    // Files of each part here.
    SettingsBundle import_bundle_{};                                 // The file read, until Import or Cancel.
    std::vector<BundleNote> import_notes_{};                         // check_settings_bundle()'s.
    SettingsParts import_parts_{};                                   // Ticked in the Import dialog.
    std::array<std::size_t, kSettingsPartCount> import_counts_{};    // Files of each part in it.
    std::array<std::size_t, kSettingsPartCount> import_replaces_{};  // Of those, files already here.
    std::string import_file_{};                                      // Its path.
};

}  // namespace logw::gui

#endif  // LOGW_GUI_GUI_APP_HPP
