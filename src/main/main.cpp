// B3313 Recompiled on RecompFrontend: its launcher (Load ROM, Start Game), settings menus, input and RT64
// render context. The natives the game calls are recomp_api.cpp, its hooks hooks.cpp, the settings config.cpp.

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cassert>
#include <vector>
#include <array>
#include <string>
#include <stdexcept>
#include <cinttypes>
#include <chrono>
#include <filesystem>

#ifndef __EMSCRIPTEN__
#include "nfd.h" // a browser has no native file dialogs; RecompFrontend asks the page instead
#endif

#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"

#define SDL_MAIN_HANDLED
#ifdef _WIN32
#include "SDL.h"
#else
#include "SDL2/SDL.h"
#include "SDL2/SDL_syswm.h"
#undef None
#undef Status
#undef LockMask
#undef ControlMask
#undef Success
#undef Always
#endif

#include "recompui/recompui.h"
#include "recompui/program_config.h"
#include "recompui/renderer.h"
#include "recompui/config.h"
#include "util/file.h"
#ifdef __EMSCRIPTEN__
#include "audio_output.h"
#endif
#include "recompinput/input_events.h"
#include "recompinput/recompinput.h"
#include "recompinput/profiles.h"
#include "recompinput/input_mapping.h"

#include "sm64.h"
#include "librecomp/game.hpp"
#include "librecomp/mods.hpp"
#include "librecomp/helpers.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <timeapi.h>
#include <DbgHelp.h>
#include <shellapi.h>
#include "SDL_syswm.h"
#endif

#include "games.hpp"
#ifdef A2AE_LIVE
#include "live_recomp.hpp"
#include "../lua/lua_menu.h"
#include "../lua/start_menu.h"
#include "lua_api.h"
#endif
#if defined(__linux__)
#include "window_icon_bmp.h"
#endif

// B3313 Recompiled's own version (Semantic Versioning), apart from upstream's 0.1.x releases.
const std::string version_string = "0.5.0";

template<typename... Ts>
void exit_error(const char* str, Ts ...args) {
    ((void)fprintf(stderr, str, args), ...);
    assert(false);
    ultramodern::error_handling::quick_exit(__FILE__, __LINE__, __FUNCTION__);
}

ultramodern::gfx_callbacks_t::gfx_data_t create_gfx() {
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    // SDL's own thread takes the Raw Input messages wired Xbox pads send, as they come, so their state is new at the
    // game's poll and not as old as the main thread's last event pump (recompinput's poll_inputs reads the other pads
    // there itself).
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");

    // Emscripten's SDL2 is built without haptics, and asking for them there fails the whole call, gamepads with it.
#ifdef __EMSCRIPTEN__
    const Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK;
#else
    const Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC;
#endif
    if (SDL_Init(sdl_subsystems) < 0) {
        exit_error("Failed to initialize SDL2: %s\n", SDL_GetError());
    }

    fprintf(stdout, "SDL Video Driver: %s\n", SDL_GetCurrentVideoDriver());
    return {};
}

ultramodern::input::connected_device_info_t get_connected_device_info(int controller_num) {
    if (recompinput::players::is_single_player_mode() || recompinput::players::get_player_is_assigned(controller_num)) {
        return ultramodern::input::connected_device_info_t{
            .connected_device = ultramodern::input::Device::Controller,
            // A Rumble Pak, as sm64-recomp reports for Shindou's rumble (its patches/rumble.c, not in this program). A2AE
            // has no rumble code (no osMotor call), so nothing uses it; it is left as it was rather than change the
            // pak status osContInit reports to the game.
            .connected_pak = ultramodern::input::Pak::RumblePak,
        };
    }

    return ultramodern::input::connected_device_info_t{
        .connected_device = ultramodern::input::Device::None,
        .connected_pak = ultramodern::input::Pak::None,
    };
}

SDL_Window* window;
// --window <w>x<h>: the size the window opens at.
static int window_width = 1600;
static int window_height = 1200;

ultramodern::renderer::WindowHandle create_window(ultramodern::gfx_callbacks_t::gfx_data_t) {
    uint32_t flags = SDL_WINDOW_RESIZABLE;

#if defined(__APPLE__)
    flags |= SDL_WINDOW_METAL;
#elif defined(RT64_SDL_WINDOW_VULKAN)
    flags |= SDL_WINDOW_VULKAN;
#endif

    window = SDL_CreateWindow(std::string{ sm64::program_name }.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        window_width, window_height, flags);
    if (window == nullptr) {
        exit_error("Failed to create window: %s\n", SDL_GetError());
    }

#if defined(__linux__)
    // On Windows SDL gives the window the executable's icon (icons/app.rc). Elsewhere the window has none until it is
    // given one: icons/icon.bmp, built in (CMakeLists.txt; tools/icon.py makes it).
    if (SDL_Surface* icon = SDL_LoadBMP_RW(SDL_RWFromConstMem(window_icon_bmp, (int)window_icon_bmp_size), 1)) {
        SDL_SetWindowIcon(window, icon);
        SDL_FreeSurface(icon);
    }
#endif

    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    SDL_GetWindowWMInfo(window, &wmInfo);

#if defined(_WIN32)
    return ultramodern::renderer::WindowHandle{ wmInfo.info.win.window, GetCurrentThreadId() };
#elif defined(__linux__) || defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    // In a browser the window is the page's canvas, sized by the page.
    return ultramodern::renderer::WindowHandle{ window };
#elif defined(__APPLE__)
    SDL_MetalView view = SDL_Metal_CreateView(window);
    return ultramodern::renderer::WindowHandle{ wmInfo.info.cocoa.window, SDL_Metal_GetLayer(view) };
#else
    static_assert(false && "Unimplemented");
#endif
}

void update_gfx(void*) {
    recompinput::handle_events();
}

static SDL_AudioCVT audio_convert;
static SDL_AudioDeviceID audio_device = 0;

// Samples come in at the game's rate and go out at the device's, both stereo floats.
static uint32_t sample_rate = 48000;
static uint32_t output_sample_rate = 48000;
constexpr uint32_t input_channels = 2;
static uint32_t output_channels = 2;

// A few frames of each buffer are repeated at the start of the next, so the resampler has context across buffers,
// and the frames they turn into are dropped again.
constexpr uint32_t duplicated_input_frames = 4;
static uint32_t discarded_output_frames;

constexpr uint32_t bytes_per_frame = input_channels * sizeof(float);

// The page plays through N64Recomp-browser's audio output (frontend/audio_output.h), not SDL's queue: Emscripten's
// SDL2 plays from the page's thread, where WebGPU's work runs, and its sound broke up whenever that thread was busy.
// Both take and count whole output frames.
#ifdef __EMSCRIPTEN__
static uint64_t get_queued_audio_bytes() {
    return uint64_t(n64recomp_browser::audio::queued_frames()) * output_channels * sizeof(float);
}

static void queue_audio(const float* samples, uint32_t byte_count) {
    n64recomp_browser::audio::queue(samples, byte_count / (output_channels * sizeof(float)));
}
#else
static uint64_t get_queued_audio_bytes() {
    return SDL_GetQueuedAudioSize(audio_device);
}

static void queue_audio(const float* samples, uint32_t byte_count) {
    SDL_QueueAudio(audio_device, samples, byte_count);
}
#endif

// Whether the sound goes quiet while the window is not in front (the Sound tab's Mute in Background), and how loud it
// is now of the main volume: it fades over a few of the game's buffers rather than stopping, and silence is still
// queued, as the game paces its sound by what is queued.
std::atomic<bool> mute_in_background = false;
float background_gain = 1;

void sm64::set_mute_in_background(bool mute) {
    mute_in_background.store(mute);
}

void queue_samples(int16_t* audio_data, size_t sample_count) {
    static std::vector<float> swap_buffer;
    static std::array<float, duplicated_input_frames * input_channels> duplicated_sample_buffer;

    size_t resampled_sample_count = sample_count + duplicated_input_frames * input_channels;
    size_t max_sample_count = std::max(resampled_sample_count, resampled_sample_count * audio_convert.len_mult);
    if (max_sample_count > swap_buffer.size()) {
        swap_buffer.resize(max_sample_count);
    }

    for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
        swap_buffer[i] = duplicated_sample_buffer[i];
    }

    // The game's samples are 16-bit, its channels in order; the Sound tab's main volume scales them.
    constexpr float fade_step = 0.25F; // of the whole, each buffer
    // Asked of the window, not told by its events: a window never in front is told nothing.
    const bool in_front = window == nullptr || (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    const float wanted = mute_in_background.load() && !in_front ? 0.0F : 1.0F;
    background_gain = wanted > background_gain ? std::min(wanted, background_gain + fade_step) : std::max(wanted, background_gain - fade_step);
    float cur_main_volume = recompui::config::sound::get_main_volume() / 100.0f * background_gain;
    for (size_t i = 0; i < sample_count; i += input_channels) {
        swap_buffer[i + 0 + duplicated_input_frames * input_channels] = audio_data[i + 0] * (1.0f / 32768.0f) * cur_main_volume;
        swap_buffer[i + 1 + duplicated_input_frames * input_channels] = audio_data[i + 1] * (1.0f / 32768.0f) * cur_main_volume;
    }

    // A2AE_SOUND_LOG: how loud the sound queued was, every 5 s, for a test with no device to hear it.
    static const bool logs_sound = getenv("A2AE_SOUND_LOG") != nullptr;
    if (logs_sound) {
        static double squares = 0;
        static double apart = 0; // how far the left and right samples differ, which mono makes 0
        static size_t counted = 0;
        for (size_t i = 0; i < sample_count; i++) {
            const double sample = swap_buffer[i + duplicated_input_frames * input_channels];
            squares += sample * sample;
        }
        for (size_t i = 0; i + 1 < sample_count; i += input_channels) {
            const double gap = swap_buffer[i + duplicated_input_frames * input_channels] - swap_buffer[i + 1 + duplicated_input_frames * input_channels];
            apart += gap * gap;
        }
        counted += sample_count;
        if (counted >= output_sample_rate * input_channels * 5) {
            printf("sound: rms %.5f, left and right apart by %.5f\n", std::sqrt(squares / static_cast<double>(counted)),
                   std::sqrt(apart / static_cast<double>(counted / 2)));
            apart = 0;
            fflush(stdout);
            squares = 0;
            counted = 0;
        }
    }

    assert(sample_count > duplicated_input_frames * input_channels);
    for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
        duplicated_sample_buffer[i] = swap_buffer[i + sample_count];
    }

    audio_convert.buf = reinterpret_cast<Uint8*>(swap_buffer.data());
    audio_convert.len = (sample_count + duplicated_input_frames * input_channels) * sizeof(swap_buffer[0]);

    if (SDL_ConvertAudio(&audio_convert) < 0) {
        printf("Error using SDL audio converter: %s\n", SDL_GetError());
        throw std::runtime_error("Error using SDL audio converter");
    }

    uint64_t cur_queued_microseconds = get_queued_audio_bytes() / (output_channels * sizeof(float)) * 1000000 / output_sample_rate;
    uint32_t num_bytes_to_queue = audio_convert.len_cvt - output_channels * discarded_output_frames * sizeof(swap_buffer[0]);
    float* samples_to_queue = swap_buffer.data() + output_channels * discarded_output_frames / 2;

    // With more than 100 ms queued (the window was dragged, a slow boot), drop samples to catch up, whole frames only:
    // SDL's queue is a byte stream, so a part of one would put every sample queued after it out of step, read as noise.
    uint32_t skip_factor = cur_queued_microseconds / 100000;
    if (skip_factor != 0) {
        uint32_t skip_ratio = 1 << skip_factor;
        uint32_t output_frame_bytes = output_channels * sizeof(swap_buffer[0]);
        num_bytes_to_queue = num_bytes_to_queue / skip_ratio / output_frame_bytes * output_frame_bytes;
        for (size_t i = 0; i < num_bytes_to_queue / (output_channels * sizeof(swap_buffer[0])); i++) {
            samples_to_queue[2 * i + 0] = samples_to_queue[2 * skip_ratio * i + 0];
            samples_to_queue[2 * i + 1] = samples_to_queue[2 * skip_ratio * i + 1];
        }
    }

    // A queue that ran empty gets a retrace of silence in front of the buffer. At each screen change the game resets
    // its sound (audio_reset_session) and, once its notes have faded, sends the AI nothing for 4 retraces while it
    // holds gAudioLoadLock, as on a console. That empties the queue's ~26 ms, and the game, which sizes each buffer by
    // what osAiGetLength says is left, grows it back by under 1 ms a retrace: left to that, the device runs short for
    // half a second into the next screen's music. The silence puts the cushion back at once, where the game has just
    // been silent anyway.
    if (cur_queued_microseconds == 0) {
        static std::vector<float> silence;
        silence.resize(size_t(output_sample_rate / 60) * output_channels);
        queue_audio(silence.data(), uint32_t(silence.size() * sizeof(silence[0])));
    }

    queue_audio(samples_to_queue, num_bytes_to_queue);
}

// What osAiGetLength reads: the frames queued, less a retrace's worth, so that the game makes enough to cover a late
// one.
size_t get_frames_remaining() {
    constexpr float buffer_offset_frames = 1.0f;
    uint64_t buffered_byte_count = get_queued_audio_bytes();
    buffered_byte_count = buffered_byte_count * 2 * sample_rate / output_sample_rate / output_channels;
    uint32_t frames_per_vi = (sample_rate / 60);
    if (buffered_byte_count > (buffer_offset_frames * bytes_per_frame * frames_per_vi)) {
        buffered_byte_count -= (buffer_offset_frames * bytes_per_frame * frames_per_vi);
    }
    else {
        buffered_byte_count = 0;
    }
    return static_cast<uint32_t>(buffered_byte_count / bytes_per_frame);
}

void update_audio_converter() {
    if (SDL_BuildAudioCVT(&audio_convert, AUDIO_F32, input_channels, sample_rate, AUDIO_F32, output_channels, output_sample_rate) < 0) {
        printf("Error creating SDL audio converter: %s\n", SDL_GetError());
        throw std::runtime_error("Error creating SDL audio converter");
    }
    discarded_output_frames = duplicated_input_frames * output_sample_rate / sample_rate;
}

void set_frequency(uint32_t freq) {
    sample_rate = freq;
    update_audio_converter();
}

void reset_audio(uint32_t output_freq) {
#ifdef __EMSCRIPTEN__
    output_freq = n64recomp_browser::audio::open(output_channels);
#else
    SDL_AudioSpec spec_desired{
        .freq = (int)output_freq,
        .format = AUDIO_F32,
        .channels = (Uint8)output_channels,
        .silence = 0,
        .samples = 0x100, // small, for the latency of SDL's own buffering
        .padding = 0,
        .size = 0,
        .callback = nullptr,
        .userdata = nullptr
    };

    audio_device = SDL_OpenAudioDevice(nullptr, false, &spec_desired, nullptr, 0);
    if (audio_device == 0) {
        exit_error("SDL error opening audio device: %s\n", SDL_GetError());
    }
    SDL_PauseAudioDevice(audio_device, 0);
#endif

    output_sample_rate = output_freq;
    update_audio_converter();
}

#ifdef A2AE_RSP_INTERPRETER
// The audio microcode, run from RDRAM by an interpreter (rsp_interpreter.cpp). Graphics tasks go to RT64.
#include "rsp_interpreter.hpp"
#else
// The audio microcode, recompiled by RSPRecomp from aspMain.us.toml (tools/recompile.sh). Graphics tasks go to RT64.
extern RspUcodeFunc aspMain_run;
#endif

RspUcodeFunc* get_rsp_microcode(const OSTask* task) {
    switch (task->t.type) {
    case M_AUDTASK:
#ifdef A2AE_RSP_INTERPRETER
        return a2ae_rsp::run;
#else
        return aspMain_run;
#endif
    default:
        fprintf(stderr, "Unknown task: %" PRIu32 "\n", task->t.type);
        return nullptr;
    }
}

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx);
gpr get_entrypoint_address();

// When the game began its frame (clock(), set by a hook on troll_frame_start in a2ae.toml), so the hook on
// display_and_vsync can tell a long frame's own work from its wait for the frame before to be drawn.
extern "C" long a2ae_frame_start = 0;

// The wall clock in seconds since 1970, as Python's time.time() gives it, so a hook's printed moment
// can be matched with tools/motion.py's captures (its start.txt).
extern "C" double a2ae_wall_seconds() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

// The game's threads (src/game/main.c) and libultra's managers.
static std::string game_thread_name(const OSThread* t) {
    std::string name = "[Game] ";

    switch (t->id) {
        case 0:
            switch (t->priority) {
                case 150:
                    name += "PIMGR";
                    break;

                case 254:
                    name += "VIMGR";
                    break;

                default:
                    name += std::to_string(t->id);
                    break;
            }
            break;

        case 1:
            name += "IDLE";
            break;

        case 3:
            name += "MAIN";
            break;

        case 4:
            name += "SOUND";
            break;

        case 5:
            name += "GAMELOOP";
            break;

        default:
            name += std::to_string(t->id);
            break;
    }

    return name;
}

// --boot (development): start the game on the launcher's first frame, as its Start Game option does, so a run
// needs nobody at the window. Needs the ROM already stored, which --rom does first.
static bool autoboot = false;

// --rom <path>: store that ROM as the game it is (checked as the launcher checks one), then boot that game as --boot
// does, so another program (the multiplayer panel) can start the game on a given ROM.
static int rom_argument = 0;
static std::u8string autoboot_game;

// The command line's argument `index` as a path. On Windows argv is in the ANSI code page, which cannot hold every
// path, so it is read again from the wide command line.
static std::filesystem::path argument_path(int index, const char* argument) {
#ifdef _WIN32
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::filesystem::path path = (wide != nullptr && index < count) ? std::filesystem::path{ wide[index] }
                                                                     : std::filesystem::path{ argument };
    LocalFree(static_cast<HLOCAL>(wide));
    return path;
#else
    return std::filesystem::path{ argument };
#endif
}

#if (defined(__linux__) || defined(_WIN32)) && !defined(__EMSCRIPTEN__)
// The folder the program's file is in, or nothing if it can't be told. Wide on Windows, for a folder whose name the
// ANSI code page can't hold.
static std::filesystem::path program_folder() {
#ifdef _WIN32
    std::wstring path(MAX_PATH, L'\0');
    while (true) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            return {};
        }
        if (length < path.size()) {
            path.resize(length);
            return std::filesystem::path{ path }.parent_path();
        }
        path.resize(path.size() * 2); // cut short
    }
#else
    std::error_code ec;
    std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path{} : exe.parent_path();
#endif
}
#endif

void on_launcher_update(recompui::LauncherMenu*) {
    static bool done = false;
    if (!autoboot || done) {
#ifdef A2AE_LIVE
        a2ae_lua::start_menu::frame();
#endif
        return;
    }
    done = true;
    const std::u8string game_id = autoboot_game.empty() ? b3313_games::latest_stored() : autoboot_game;
    if (game_id.empty()) {
        fprintf(stderr, "--boot: no valid stored ROM, staying in the launcher\n");
        return;
    }
    b3313_games::start(game_id);
}

void on_launcher_init(recompui::LauncherMenu* menu) {
#ifdef A2AE_LIVE
    (void)menu;
    a2ae_lua::start_menu::prepare();
#else
    b3313_games::add_launcher_options(menu);
#endif
}

void enable_texture_pack(recomp::mods::ModContext& context, const recomp::mods::ModHandle& mod) {
    recompui::renderer::enable_texture_pack(context, mod);
}

void disable_texture_pack(recomp::mods::ModContext&, const recomp::mods::ModHandle& mod) {
    recompui::renderer::disable_texture_pack(mod);
}

void reorder_texture_pack(recomp::mods::ModContext&) {
    recompui::renderer::trigger_texture_pack_update();
}

// The gamepad's default layout, the player's own on an Xbox controller: Y jumps (N64 A), B attacks
// (N64 B), the left trigger crouches (Z), the right stick is the C buttons, the shoulders are L
// and R. Xbox A, X, the right trigger and the stick clicks are left free. Only the defaults:
// bindings changed in the Controls menu are saved and win.
static void set_xbox_layout() {
    using recompinput::GameInput;
    using recompinput::InputField;
    const auto button = [](SDL_GameControllerButton b) { return InputField::controller_digital(b); };
    const auto axis = [](SDL_GameControllerAxis a, bool positive) { return InputField::controller_analog(a, positive); };
    recompinput::set_default_mapping_for_controller(GameInput::A, { button(SDL_CONTROLLER_BUTTON_Y) });
    recompinput::set_default_mapping_for_controller(GameInput::B, { button(SDL_CONTROLLER_BUTTON_B) });
    recompinput::set_default_mapping_for_controller(GameInput::Z, { axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, true) });
    recompinput::set_default_mapping_for_controller(GameInput::L, { button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) });
    recompinput::set_default_mapping_for_controller(GameInput::R, { button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) });
    recompinput::set_default_mapping_for_controller(GameInput::START, { button(SDL_CONTROLLER_BUTTON_START) });
    recompinput::set_default_mapping_for_controller(GameInput::C_LEFT, { axis(SDL_CONTROLLER_AXIS_RIGHTX, false) });
    recompinput::set_default_mapping_for_controller(GameInput::C_RIGHT, { axis(SDL_CONTROLLER_AXIS_RIGHTX, true) });
    recompinput::set_default_mapping_for_controller(GameInput::C_UP, { axis(SDL_CONTROLLER_AXIS_RIGHTY, false) });
    recompinput::set_default_mapping_for_controller(GameInput::C_DOWN, { axis(SDL_CONTROLLER_AXIS_RIGHTY, true) });
}

#ifdef _WIN32
// A crash's minidump, written to the file A2AE_CRASH_DUMP names (set by whatever starts the game for a test), which
// `lldb -c <dump> <exe>` opens with the program's symbols. It stands in for running the game under
// lldb, which slowed RT64 (frames of up to 700 ms while areas loaded) where the game alone has none.
static wchar_t crash_dump_path[MAX_PATH];

static LONG WINAPI write_crash_dump(EXCEPTION_POINTERS* exception) {
    HANDLE file = CreateFileW(crash_dump_path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION info{ GetCurrentThreadId(), exception, FALSE };
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpWithThreadInfo, &info, nullptr,
            nullptr);
        CloseHandle(file);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// The first access violation, seen before any handler of the thread's or a filter set later: a program injected
// into the game (a screen recorder's capture hook, say) may set its own filter over this one, and a fault then
// ended the game with no dump. The program makes no access violation on purpose, so the first is the fault.
static LONG WINAPI write_first_fault(EXCEPTION_POINTERS* exception) {
    static LONG written = 0;
    if (exception->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && InterlockedExchange(&written, 1) == 0) {
#ifdef A2AE_LIVE
        printf("fault at %p on thread %lu\n", exception->ExceptionRecord->ExceptionAddress, GetCurrentThreadId());
        a2ae_live::print_trace_at_fault();
#endif
        write_crash_dump(exception);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

#ifdef A2AE_LIVE
// A fault that ends the game, whether or not a dump is asked for: the Lua mods are told, so that if one of their
// functions was running the next start runs none and names it (a2ae_lua::note_crash). Seen first, as above, so that
// another program's filter cannot hide it.
static LONG WINAPI tell_mods_of_fault(EXCEPTION_POINTERS* exception) {
    switch (exception->ExceptionRecord->ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_IN_PAGE_ERROR:
        a2ae_lua::note_crash();
        break;
    default:
        break;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static void catch_crashes() {
#ifdef A2AE_LIVE
    AddVectoredExceptionHandler(1, tell_mods_of_fault);
#endif
    const DWORD length = GetEnvironmentVariableW(L"A2AE_CRASH_DUMP", crash_dump_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return;
    }
    SetUnhandledExceptionFilter(write_crash_dump);
    AddVectoredExceptionHandler(1, write_first_fault);
    // A2AE_CRASH_TEST crashes on purpose, to check that a dump is written and lldb reads it.
    if (GetEnvironmentVariableW(L"A2AE_CRASH_TEST", nullptr, 0) != 0) {
        *static_cast<volatile int*>(nullptr) = 0; // NOLINT(clang-analyzer-core.NullDereference): on purpose
    }
}
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    catch_crashes();
#endif
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--boot") == 0) {
            autoboot = true;
        }
        else if (strcmp(argv[i], "--rom") == 0 && i + 1 < argc) {
            rom_argument = ++i;
        }
        else if (strcmp(argv[i], "--window") == 0 && i + 1 < argc) {
            sscanf(argv[++i], "%dx%d", &window_width, &window_height);
        }
    }

    recomp::Version project_version{};
    if (!recomp::Version::from_string(version_string, project_version)) {
        ultramodern::error_handling::message_box(("Invalid version string: " + version_string).c_str());
        return EXIT_FAILURE;
    }

    // Made whole before the working directory may change below.
    std::filesystem::path rom_path;
    if (rom_argument != 0) {
        std::error_code ec;
        rom_path = std::filesystem::absolute(argument_path(rom_argument, argv[rom_argument]), ec);
    }

#if (defined(__linux__) || defined(_WIN32)) && !defined(__EMSCRIPTEN__)
    // RecompFrontend finds assets/ (and portable.txt) in the working directory, and so does this fork its .toml files,
    // which a desktop launcher, a shortcut or a shell elsewhere doesn't set to the release's folder: when assets/ isn't
    // there, work from the program's own folder, or from the folder above it, which in a build (build-live\) is the
    // repository's. A dev build run from the repo's root keeps the root, which is where assets/ is.
    {
        std::error_code ec;
        if (!std::filesystem::is_directory("assets", ec)) {
            const std::filesystem::path exe_dir = program_folder();
            for (const std::filesystem::path& dir : { exe_dir, exe_dir.parent_path() }) {
                if (!dir.empty() && std::filesystem::is_directory(dir / "assets", ec)) {
                    std::filesystem::current_path(dir, ec);
                    break;
                }
            }
        }
    }
#endif

#ifdef _WIN32
    timeBeginPeriod(1);
    SetConsoleOutputCP(CP_UTF8);
    // wasapi; directsound has had sample queueing issues. One already set wins, so a test can record the game's sound
    // with SDL's disk driver (SDL_AUDIODRIVER=disk, SDL_DISKAUDIOFILE) instead of playing it.
    SDL_setenv("SDL_AUDIODRIVER", "wasapi", false);
#endif

#ifndef __EMSCRIPTEN__
    NFD_Init();
#endif

    recompui::programconfig::set_program_name(std::string{ sm64::program_name });
    recompui::programconfig::set_program_id(std::u8string{ sm64::program_id });

#ifdef A2AE_LIVE
    a2ae_lua::menu::take_over();
    a2ae_lua::set_program_version(version_string);
    // Each game's configuration must have been made for the ROM the runtime takes as that game, or its code would be
    // recompiled wrong: checked before anything opens. Started with --rom, by another program that
    // reads what it prints, it only prints; started by a player, it shows the message too, as it does a failure to
    // recompile when the game starts.
    a2ae_live::show_failures(rom_argument == 0);
    if (const std::string wrong = b3313_games::check_configurations(); !wrong.empty()) {
        fprintf(stderr, "%s\n", wrong.c_str());
        fflush(stderr);
        if (rom_argument == 0) {
            recompui::message_box(wrong.c_str());
        }
        return EXIT_FAILURE;
    }
#endif

    SDL_InitSubSystem(SDL_INIT_AUDIO);
    reset_audio(48000);

    std::u8string controller_db_path = (recompui::file::get_program_path() / "recompcontrollerdb.txt").u8string();
    if (SDL_GameControllerAddMappingsFromFile(reinterpret_cast<const char*>(controller_db_path.c_str())) < 0) {
        fprintf(stderr, "Failed to load controller mappings: %s\n", SDL_GetError());
    }
    // A player's own mappings, in SDL's format (SDL_GameControllerDB's gamecontrollerdb.txt, or lines from a mapping
    // tool), from gamecontrollerdb.txt in the folder the settings are kept in: read after the program's, so a pad both
    // map takes the player's.
    const std::filesystem::path own_mappings = recompui::file::get_app_folder_path() / "gamecontrollerdb.txt";
    if (std::filesystem::exists(own_mappings)) {
        const std::u8string own_path = own_mappings.u8string();
        const int added = SDL_GameControllerAddMappingsFromFile(reinterpret_cast<const char*>(own_path.c_str()));
        if (added < 0) {
            fprintf(stderr, "Failed to load %s: %s\n", reinterpret_cast<const char*>(own_path.c_str()), SDL_GetError());
        } else {
            printf("Controller mappings from %s: %d\n", reinterpret_cast<const char*>(own_path.c_str()), added);
        }
    }

    // Lato, under the SIL Open Font License like Noto Emoji (assets/FONTS-LICENSE.txt, RmlUi's copy of both), in place
    // of upstream's Chiaro, which is Fontworks' and may not be given out.
    recompui::register_primary_font("LatoLatin-Regular.ttf", "LatoLatin");
    recompui::register_extra_font("LatoLatin-Bold.ttf");

    recomp::register_config_path(recompui::file::get_app_folder_path());

    for (const auto& game : supported_games) {
        recomp::register_game(game);
    }

    if (rom_argument != 0) {
        const b3313_games::Stored stored = b3313_games::store_rom(rom_path);
        if (stored.error != recomp::RomValidationError::Good) {
            fprintf(stderr, "--rom %s: %s\n", argv[rom_argument], b3313_games::rom_error_text(stored.error));
            return EXIT_FAILURE;
        }
        autoboot = true;
        autoboot_game = stored.game_id;
    }

    recompui::register_ui_exports();

    sm64::register_overlays();

    recompinput::players::set_single_player_mode(true);

    set_xbox_layout();
    sm64::init_config();

    recompui::register_launcher_init_callback(on_launcher_init);
    recompui::register_launcher_update_callback(on_launcher_update);

    recomp::rsp::callbacks_t rsp_callbacks{
        .get_rsp_microcode = get_rsp_microcode,
    };

    ultramodern::renderer::callbacks_t renderer_callbacks{
        .create_render_context = [](uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode) {
            return recompui::renderer::create_render_context(rdram, window_handle, ultramodern::renderer::PresentationMode::PresentEarly, developer_mode);
        },
    };

    ultramodern::gfx_callbacks_t gfx_callbacks{
        .create_gfx = create_gfx,
        .create_window = create_window,
        .update_gfx = update_gfx,
    };

    ultramodern::audio_callbacks_t audio_callbacks{
        .queue_samples = queue_samples,
        .get_frames_remaining = get_frames_remaining,
        .set_frequency = set_frequency,
    };

    ultramodern::input::callbacks_t input_callbacks{
        .poll_input = recompinput::poll_inputs,
        .get_input = recompinput::profiles::get_n64_input,
        .set_rumble = recompinput::set_rumble,
        .get_connected_device_info = get_connected_device_info,
    };

    ultramodern::events::callbacks_t thread_callbacks{
#ifdef A2AE_LIVE
        .vi_callback = sm64::rumble_retrace,
#else
        .vi_callback = recompinput::update_rumble,
#endif
        .gfx_init_callback = nullptr,
    };

    ultramodern::error_handling::callbacks_t error_handling_callbacks{
        .message_box = recompui::message_box,
    };

    // Texture packs: an .rtz holding an rt64.json.
    recomp::mods::ModContentType texture_pack_content_type{
        .content_filename = "rt64.json",
        .allow_runtime_toggle = true,
        .on_enabled = enable_texture_pack,
        .on_disabled = disable_texture_pack,
        .on_reordered = reorder_texture_pack,
    };
    auto texture_pack_content_type_id = recomp::mods::register_mod_content_type(texture_pack_content_type);
    recomp::mods::register_mod_container_type("rtz", std::vector{ texture_pack_content_type_id }, false);

    // Value-initialized: the runtime calls create_window only while cfg.window_handle is empty.
    recomp::Configuration cfg{};
    cfg.project_version = project_version;
    cfg.rsp_callbacks = rsp_callbacks;
    cfg.renderer_callbacks = renderer_callbacks;
    cfg.audio_callbacks = audio_callbacks;
    cfg.input_callbacks = input_callbacks;
    cfg.gfx_callbacks = gfx_callbacks;
    cfg.events_callbacks = thread_callbacks;
    cfg.error_handling_callbacks = error_handling_callbacks;
    cfg.threads_callbacks = { .get_game_thread_name = game_thread_name };
    recomp::start(cfg);

#ifndef __EMSCRIPTEN__
    NFD_Quit();
#endif

#ifdef _WIN32
    timeEndPeriod(1);
#endif

    return EXIT_SUCCESS;
}
