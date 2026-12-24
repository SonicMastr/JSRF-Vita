#include "options.h"

#include <stdlib.h>

namespace jet2::device {

namespace {

bool apply_switch(bool & option, const std::string & value) {
    if (value == "1" || value == "on") option = true;
    else if (value == "0" || value == "off") option = false;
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

bool apply_frames(unsigned & option, const std::string & value) {
    char * end = nullptr;
    const unsigned long number = strtoul(value.c_str(), &end, 10);
    if (value.empty() || *end || number > 1000000) return false;
    option = unsigned(number);
    return true;
}

}  // namespace

bool apply_option(Options & options, const std::string & name, const std::string & value) {
    if (name == "--device-timing") return apply_switch(options.timing, value);
    if (name == "--verify-thread") return apply_switch(options.verify_thread, value);
    if (name == "--verify-kept") return apply_verify(options, value);
    if (name == "--verify-longest") return apply_frames(options.verify_longest, value);
    if (name == "--check-address") return apply_switch(options.check_address, value);
    if (name == "--cull") return parse_cull_mode(value.c_str(), options.cull);
    if (name == "--prepare") return parse_prepare_mode(value.c_str(), options.prepare);
    return false;
}

}  // namespace jet2::device
