#pragma once

#include <string>
#include <utility>

namespace ms::core
{
    /** Lightweight success/failure value for operations that can fail for reasons the
        user should see (file not found, device unavailable). Not for the audio thread. */
    class [[nodiscard]] Result
    {
    public:
        static Result success() { return Result { true, {} }; }
        static Result failure (std::string message) { return Result { false, std::move (message) }; }

        [[nodiscard]] bool ok() const noexcept { return succeeded; }
        [[nodiscard]] bool failed() const noexcept { return ! succeeded; }
        [[nodiscard]] const std::string& message() const noexcept { return errorMessage; }

    private:
        Result (bool ok, std::string message) : succeeded (ok), errorMessage (std::move (message)) {}

        bool succeeded;
        std::string errorMessage;
    };
}
