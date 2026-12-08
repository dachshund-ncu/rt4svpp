#ifndef RT4SVPP_CLI_RUNNER_H
#define RT4SVPP_CLI_RUNNER_H

#include "session.h"

#include <iosfwd>

class CliRunner {
public:
    // Returns 0 on success, non-zero on failure.
    int run(Session session) const;
    static void process(spectral_container& data, const CliOptions& options,
                        std::ostream& output, const std::function<void()>& checkpoint = {});
};

#endif
