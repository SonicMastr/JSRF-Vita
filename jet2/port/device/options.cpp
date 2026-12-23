#include "options.h"

#include <stdlib.h>

namespace jet2::device {

namespace {

bool apply_timing(Options & options, const std::string & value) {
    if (value == "1" || value == "on") options.timing = true;
    else if (value == "0" || value == "off") options.timing = false;
    else return false;
    return true;
}

bool apply_verify(Options & options, const std::string & value) {
    unsigned interval = 0;
    if (value == "all") interval = 1;
    else if (value != "off") {
        char * end = nullptr;
        const unsigned long number = strtoul(value.c_str(), &end, 10);
        if (value.empty() || *end || number > 1000000) return false;
        interval = unsigned(number);
    }
    options.verify_interval = interval;
    options.verify_all = interval == 1;
    return true;
}

}  // namespace

bool apply_option(Options & options, const std::string & name, const std::string & value) {
    if (name == "--device-timing") return apply_timing(options, value);
    if (name == "--verify-kept") return apply_verify(options, value);
    return false;
}

}  // namespace jet2::device
