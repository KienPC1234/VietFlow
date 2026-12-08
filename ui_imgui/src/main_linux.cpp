#include "app_window.h"
#include "embedded_fonts.h"
#include "theme.h"

#include <clocale>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

void SpawnDetached(const char* const argv[]) {
    const pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        setsid();
        const pid_t grand = fork();
        if (grand == 0) {
            const int dev_null = open("/dev/null", O_RDWR);
            if (dev_null >= 0) {
                dup2(dev_null, STDIN_FILENO);
                dup2(dev_null, STDOUT_FILENO);
                dup2(dev_null, STDERR_FILENO);
                if (dev_null > STDERR_FILENO) close(dev_null);
            }
            execvp(argv[0], const_cast<char* const*>(argv));
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}

void NotifyFcitx5Reload() {
    static const char* const kDbusSend[] = {
        "dbus-send",
        "--session",
        "--type=method_call",
        "--dest=org.fcitx.Fcitx5",
        "/controller",
        "org.fcitx.Fcitx.Controller1.ReloadAddonConfig",
        "string:vietflow",
        nullptr
    };
    SpawnDetached(kDbusSend);
}

} // namespace

int main(int argc, char** argv) {
    std::setlocale(LC_ALL, "");
    std::string config_path;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        }
    }

    vietflow::SetEmbeddedFontData(vietflow::kEmbeddedNerdFontData, vietflow::kEmbeddedNerdFontSize);
    vietflow::SetTrayFontData(vietflow::kEmbeddedTrayFontData, vietflow::kEmbeddedTrayFontSize);

    return vietflow::RunAppWindow(config_path, false, NotifyFcitx5Reload);
}
