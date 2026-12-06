// B3313 Recompiled on RecompFrontend: its launcher (Load ROM, Start Game), settings menus, input and RT64
// render context. The natives the game calls are recomp_api.cpp, its hooks hooks.cpp, the settings config.cpp.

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

#include "icon_bytes.h"
#ifdef A2AE_LIVE
#include "live_recomp.hpp"
#endif
#if defined(__linux__)
#include "window_icon_bmp.h"
#endif

// B3313 Recompiled's own version (Semantic Versioning), apart from upstream's 0.1.x releases.
const std::string version_string = "0.1.0";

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
    float cur_main_volume = recompui::config::sound::get_main_volume() / 100.0f;
    for (size_t i = 0; i < sample_count; i += input_channels) {
        swap_buffer[i + 0 + duplicated_input_frames * input_channels] = audio_data[i + 0] * (1.0f / 32768.0f) * cur_main_volume;
        swap_buffer[i + 1 + duplicated_input_frames * input_channels] = audio_data[i + 1] * (1.0f / 32768.0f) * cur_main_volume;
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

// When the game began its frame (clock(), set by a hook on func_807F1C00 in a2ae.toml), so the hook on
// display_and_vsync can tell a long frame's own work from its wait for the frame before to be drawn.
extern "C" long a2ae_frame_start = 0;

// The wall clock in seconds since 1970, as Python's time.time() gives it, so a hook's printed moment
// can be matched with tools/motion.py's captures (its start.txt).
extern "C" double a2ae_wall_seconds() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

// One game a program: the plain build's or, built with A2AE_MULTIPLAYER, the multiplayer ROM's, whose code is
// recompiled from that ROM.
std::vector<recomp::GameEntry> supported_games = {
#ifdef A2AE_MULTIPLAYER
    {
        // B3313 Multiplayer's a2ae-multiplayer.z64: A2AE with the multiplayer code. Its XXH3, A2AE_MP_ROM_HASH, is
        // a2ae-mp.toml's (CMakeLists.txt), which tools/recomp_a2ae.sh mp writes along with the code recompiled from
        // the ROM, so the two never differ. Its own game id keeps its stored ROM and its save apart from plain A2AE's.
        .rom_hash = A2AE_MP_ROM_HASH,
        .internal_name = "BUILD 3313",
        .display_name = "B3313 A2AE Multiplayer",
        .game_id = u8"b3313.a2ae.mp",
        .mod_game_id = "b3313a2aemp",
        .save_type = recomp::SaveType::Eep4k,
        .thumbnail_bytes = std::span<const char>(icon_bytes),
        .is_enabled = true,
        .entrypoint_address = get_entrypoint_address(),
        .entrypoint = recomp_entrypoint,
#ifdef A2AE_LIVE
        // The code is recompiled from the ROM here, before the game starts (live_recomp.cpp).
        .on_init_callback = a2ae_live::on_init,
#endif
    },
#else
    {
        // XXH3 of B3313 A2AE, unshifted (the multiplayer project's Bee/a2ae.z64), SHA-1
        // 781ea1eff362728d9a5bad361c3e050caeeff4c5.
        .rom_hash = 0x5b61275304d2ab88ULL,
        .internal_name = "BUILD 3313",
        .display_name = "B3313 A2AE",
        .game_id = u8"b3313.a2ae",
        .mod_game_id = "b3313a2ae",
        .save_type = recomp::SaveType::Eep4k,
        .thumbnail_bytes = std::span<const char>(icon_bytes),
        .is_enabled = true,
        .entrypoint_address = get_entrypoint_address(),
        .entrypoint = recomp_entrypoint,
    },
#endif
};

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

// --rom <path>: store that ROM as this program's game (checked as the launcher checks one), then boot it as --boot
// does, so another program (the multiplayer panel) can start the game on a given ROM.
static int rom_argument = 0;

static const char* rom_error_text(recomp::RomValidationError error) {
    switch (error) {
        case recomp::RomValidationError::FailedToOpen:
            return "the file could not be read";
        case recomp::RomValidationError::NotARom:
            return "the file is not an N64 ROM";
        case recomp::RomValidationError::IncorrectRom:
            return "the ROM is not this program's game";
        case recomp::RomValidationError::NotYet:
            return "the ROM's game is not supported yet";
        case recomp::RomValidationError::IncorrectVersion:
            return "the ROM is another version of this program's game (its hash differs)";
        default:
            return "the ROM could not be stored";
    }
}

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

void on_launcher_update(recompui::LauncherMenu*) {
    static bool done = false;
    if (!autoboot || done) {
        return;
    }
    done = true;
    std::u8string game_id = supported_games[0].game_id;
    if (!recomp::is_rom_valid(game_id)) {
        fprintf(stderr, "--boot: no valid stored ROM, staying in the launcher\n");
        return;
    }
    recomp::start_game(game_id, "");
    recompui::hide_all_contexts();
}

void on_launcher_init(recompui::LauncherMenu* menu) {
    const recomp::GameEntry& game = supported_games[0];
    auto game_options_menu = menu->init_game_options_menu(game.game_id, game.mod_game_id, game.display_name, game.thumbnail_bytes);
    game_options_menu->add_default_options();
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
// A crash's minidump, written to the file A2AE_CRASH_DUMP names (tools/playtest.ps1 names one), which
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

static void catch_crashes() {
    const DWORD length = GetEnvironmentVariableW(L"A2AE_CRASH_DUMP", crash_dump_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return;
    }
    SetUnhandledExceptionFilter(write_crash_dump);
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

#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    // RecompFrontend finds assets/ (and portable.txt) in the working directory, which a desktop launcher or a shell
    // elsewhere doesn't set to the release's folder: when assets/ isn't there, work from the program's own folder.
    // A dev build run from the repo's root keeps the root, which is where assets/ is.
    {
        std::error_code ec;
        if (!std::filesystem::is_directory("assets", ec)) {
            std::filesystem::path exe_dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
            if (!ec && std::filesystem::is_directory(exe_dir / "assets", ec)) {
                std::filesystem::current_path(exe_dir, ec);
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
    // The configuration must have been made for the ROM this program takes, which the runtime holds every ROM to, or
    // the code would be recompiled wrong: checked before anything opens. Started with --rom, by another program that
    // reads what it prints, it only prints; started by a player, it shows the message too.
    if (const std::string wrong = a2ae_live::check_configuration(A2AE_MP_ROM_HASH); !wrong.empty()) {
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

    // Lato, under the SIL Open Font License like Noto Emoji (assets/FONTS-LICENSE.txt, RmlUi's copy of both), in place
    // of upstream's Chiaro, which is Fontworks' and may not be given out.
    recompui::register_primary_font("LatoLatin-Regular.ttf", "LatoLatin");
    recompui::register_extra_font("LatoLatin-Bold.ttf");

    recomp::register_config_path(recompui::file::get_app_folder_path());

    for (const auto& game : supported_games) {
        recomp::register_game(game);
    }

    if (rom_argument != 0) {
        const recomp::RomValidationError error = recomp::select_rom(argument_path(rom_argument, argv[rom_argument]),
            supported_games[0].game_id);
        if (error != recomp::RomValidationError::Good) {
            fprintf(stderr, "--rom %s: %s\n", argv[rom_argument], rom_error_text(error));
            return EXIT_FAILURE;
        }
        autoboot = true;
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
        .vi_callback = recompinput::update_rumble,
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
