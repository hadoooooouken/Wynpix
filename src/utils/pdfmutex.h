#pragma once

#include <mutex>

namespace WynpixPdf {

// PDFium (wrapped by Qt's QPdfDocument) shares internal global state and is
// not thread-safe across concurrent document instances. Serialize all direct
// QPdfDocument operations on this process-wide mutex.
inline std::mutex &documentMutex()
{
    static std::mutex mutex;
    return mutex;
}

} // namespace WynpixPdf
