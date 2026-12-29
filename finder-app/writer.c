#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

static void report_error(const char *action, const char *path)
{
    const char *reason = strerror(errno);

    syslog(LOG_ERR, "Could not %s %s: %s", action, path, reason);
    fprintf(stderr, "Error: could not %s %s: %s\n", action, path, reason);
}

static bool write_all(int fd, const char *data, size_t length)
{
    while (length > 0) {
        ssize_t written = write(fd, data, length);

        if (written == -1) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        data += written;
        length -= (size_t)written;
    }
    return true;
}

static bool write_file(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    if (fd == -1) {
        report_error("open", path);
        return false;
    }

    if (!write_all(fd, text, strlen(text)) || !write_all(fd, "\n", 1)) {
        report_error("write to", path);
        close(fd);
        return false;
    }

    if (close(fd) == -1) {
        report_error("close", path);
        return false;
    }
    return true;
}

int main(int argc, char *argv[])
{
    openlog("writer", LOG_PID, LOG_USER);

    if (argc != 3) {
        syslog(LOG_ERR, "Expected 2 arguments but got %d", argc > 0 ? argc - 1 : 0);
        fprintf(stderr, "Error: expected 2 arguments\nUsage: writer <writefile> <writestr>\n");
        closelog();
        return EXIT_FAILURE;
    }

    const char *writefile = argv[1];
    const char *writestr = argv[2];

    syslog(LOG_DEBUG, "Writing %s to %s", writestr, writefile);
    bool success = write_file(writefile, writestr);

    closelog();
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
