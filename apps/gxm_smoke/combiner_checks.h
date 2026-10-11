#pragma once
#include <rhi/gxm_diagnostic.h>
bool combiner_checks(rhi::GxmDiagnosticBackend &, unsigned &frames, std::string &err);
bool specialized_combiner_checks(rhi::GxmStreamPool, std::string& err);
