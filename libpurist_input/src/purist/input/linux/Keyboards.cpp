#include "Keyboards.h"
#include "EvdevKeyboard.h"
#include <purist/input/InputProvider.h>
#include <purist/exceptions.h>

#include <Resource.h>

#include <cerrno>
#include <algorithm>
#include <memory>
#include <vector>
#include <cstring>
#include <iostream>
#include <unordered_set>
#include <xkbcommon/xkbcommon.h>

static Resource Compose_res = LOAD_RESOURCE(res_locale_en_US_UTF_8_Compose);

namespace purist::input {

Keyboards::Keyboards(std::shared_ptr<input::KeyboardHandler> keyboardHandler) 
    : keyboardHandler(keyboardHandler) {

    initialize();
}

Keyboards::~Keyboards() {
    if (ctx) {
        xkb_context_unref(ctx);
    }
    if (keymap) {
        xkb_keymap_unref(keymap);
    }
    if (compose_table) {
        xkb_compose_table_unref(compose_table);
    }
}

void Keyboards::initialize() {
    bool no_default = true;

    if (no_default) {
        ctx = xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES);
        if (!ctx) {
            throw errcode_exception(-1, "Couldn't create xkb context");
        }

        const char *includes[64];
        size_t num_includes = 0;
        bool verbose = false;
        if (verbose) {
            xkb_context_set_log_level(ctx, XKB_LOG_LEVEL_DEBUG);
            xkb_context_set_log_verbosity(ctx, 10);
        }

        #define DEFAULT_INCLUDE_PATH_PLACEHOLDER "/usr/share/X11/xkb/"
        if (num_includes == 0) {
            includes[num_includes++] = DEFAULT_INCLUDE_PATH_PLACEHOLDER;
            includes[num_includes++] = "/usr/share/X11/locale/";
        }

        for (size_t i = 0; i < num_includes; i++) {
            const char *include = includes[i];
            if (strcmp(include, DEFAULT_INCLUDE_PATH_PLACEHOLDER) == 0)
                xkb_context_include_path_append_default(ctx);
            else
                xkb_context_include_path_append(ctx, include);
        }
    } else {
        ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        if (!ctx) {
            throw errcode_exception(-1, "Couldn't create xkb context");
        }
        xkb_context_include_path_append_default(ctx);
    }

    /////////////


    if (keymap_path) {
        FILE *file = fopen(keymap_path, "rb");
        if (!file) {
            fprintf(stderr, "Couldn't open '%s': %s\n",
                    keymap_path, strerror(errno));
            throw std::runtime_error("ERROR");  // TODO fix message
        }
        keymap = xkb_keymap_new_from_file(ctx, file,
                                          XKB_KEYMAP_FORMAT_TEXT_V1,
                                          XKB_KEYMAP_COMPILE_NO_FLAGS);
        fclose(file);
    }
    else {
        // const char *rules = NULL;
        // const char *model = "pc105";
        // const char *layout = "us";
        // const char *variant = "altgr-intl";
        // const char *options = "grp:alt_shift_toggle";

        // struct xkb_rule_names rmlvo = {
        //     .rules = (rules == NULL || rules[0] == '\0') ? NULL : rules,
        //     .model = (model == NULL || model[0] == '\0') ? NULL : model,
        //     .layout = (layout == NULL || layout[0] == '\0') ? NULL : layout,
        //     .variant = (variant == NULL || variant[0] == '\0') ? NULL : variant,
        //     .options = (options == NULL || options[0] == '\0') ? NULL : options
        // };

        // if (!rules && !model && !layout && !variant && !options)
        //     keymap = xkb_keymap_new_from_names(ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
        // else

        struct xkb_rule_names rmlvo = {
            .rules = nullptr,
            .model = nullptr,//"pc105",
            .layout = "us,ru,il",
            .variant = nullptr,
            .options = "grp:alt_shift_toggle"
        };

        // keymap = xkb_keymap_new_from_names(ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);

        keymap = xkb_keymap_new_from_names(ctx, &rmlvo, XKB_KEYMAP_COMPILE_NO_FLAGS);

        if (!keymap) {
            // fprintf(stderr,
            //         "Failed to compile RMLVO: '%s', '%s', '%s', '%s', '%s'\n",
            //         rmlvo.rules, rmlvo.model, rmlvo.layout, rmlvo.variant, rmlvo.options);
            throw std::runtime_error("ERROR");  // TODO fix message
        }
    }

    if (!keymap) {
        throw std::runtime_error("Couldn't create xkb keymap");
    }

    if (with_compose) {
        char* locale = setlocale(LC_CTYPE, NULL);
//        compose_table =
//            xkb_compose_table_new_from_locale(ctx, locale,
//                                              XKB_COMPOSE_COMPILE_NO_FLAGS);

        // The original file taken from /usr/share/X11/locale/en_US.UTF-8/Compose
        compose_table =
            xkb_compose_table_new_from_buffer(ctx,
                                  Compose_res.data(), Compose_res.size(),
                                  "en_US.UTF-8",
                                  XKB_COMPOSE_FORMAT_TEXT_V1, XKB_COMPOSE_COMPILE_NO_FLAGS);

        if (!compose_table) {
            throw std::runtime_error("Couldn't create compose from locale");
        }
    }
}

void Keyboards::updateHardware() {
    if (keyboards_poll_counter % polls_between_updates == 0) {
        // Probing keyboards.  Scan /dev/input/event* (not the by-path symlinks,
        // which the gamepad/remote do not have) and let is_keyboard() decide
        // whether each EV_KEY device is wanted.
        std::shared_ptr<input::EvdevKeyboard> keyboard;
        fs::path input_path = "/dev/input/";
        if (fs::is_directory(input_path)) {
            for (const auto & entry : fs::directory_iterator(input_path)) {
                std::string name = entry.path().filename().string();
                if (name.compare(0, 5, "event") != 0)
                    continue;
                fs::path device_path = entry.path();
                // Looking for an existing keyboard
                bool exists = false;
                for (auto kbd : *this) {
                    if (kbd->getNode() == device_path) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    keyboard = std::make_shared<input::EvdevKeyboard>(device_path);
                    if (keyboard->initializeAndProbe(keymap, compose_table, keyboardHandler)) {
                        std::cout << "Adding found keyboard: " << device_path << std::endl;
                        this->push_back(keyboard);
                        //break;  // Success
                    }
                }
            }
        }
        keyboards_poll_counter = 0;
    }
    keyboards_poll_counter ++;
}

std::vector<EventHandle> Keyboards::getEventHandles() {
    nfds_t nfds = this->size();

    std::vector<EventHandle> fds(nfds);

    auto fds_iter = fds.begin();
    for (auto& kbd : *this) {
        fds_iter->fd = kbd->getFd();
        fds_iter->events = POLLIN;
        fds_iter->revents = 0;
        
        fds_iter++;
    }
    return fds;
}

void Keyboards::processFd(std::vector<EventHandle>::iterator& fds_iter)
{
    std::unordered_set<std::shared_ptr<EvdevKeyboard>> disconnected_keyboards;

    for (int i = 0; i < this->size(); i++) {
        std::shared_ptr<EvdevKeyboard> found_kbd = nullptr;
        for (auto& kbd : *this) {
            if (kbd->getFd() == fds_iter->fd) {
                found_kbd = kbd;
                break;
            }
        }

        if (found_kbd == nullptr) {
            throw errcode_exception(-1, std::string("Can't find a keyboard with fd = ") + std::to_string(fds_iter->fd));
        }
        
        if (fds_iter->revents != 0) {
            if (!found_kbd->read_keyboard(with_compose)) {
                std::cerr << "Keyboard " << found_kbd->getNode() << " was disconnected" << std::endl;
                disconnected_keyboards.insert(found_kbd);
            }
        }
        
        // This iter has been processed. Incrementing it to the next
        fds_iter++;
    }

    // Erasing disconnected keyboards
    this->erase(std::remove_if(this->begin(), this->end(), [&disconnected_keyboards](std::shared_ptr<EvdevKeyboard> item) {
        return disconnected_keyboards.count(item) > 0;
    }), this->end());
}

std::shared_ptr<DeviceClassProvider> createInputProvider(std::shared_ptr<input::KeyboardHandler> keyboardHandler) {
    return std::make_shared<Keyboards>(keyboardHandler);
}

}
