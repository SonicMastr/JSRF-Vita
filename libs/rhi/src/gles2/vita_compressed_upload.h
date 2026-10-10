#pragma once

namespace rhi::gles2 {
int compressed_upload_status(); // First wait failure, retained until the native host ends the process.
void record_compressed_upload_error(int status); // Success never overwrites an earlier failure.

// The verified vitaGL mip uploader reallocates its destination before submitting
// asynchronous GXM writes (M15 Vita driver notes). Drain both sides of that call.
template <typename Finish, typename Upload>
int upload_compressed_synchronously(Finish finish, Upload upload) {
    const int result = finish();
    if (result) return result;
    upload();
    return finish();
}

}  // namespace rhi::gles2
