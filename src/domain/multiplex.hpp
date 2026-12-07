#pragma once

#include <optional>

#include "domain/frequency.hpp"
#include "domain/plp.hpp"

namespace qvn::domain {

class TerrestrialMultiplex;
class CableMultiplex;
class SatelliteMultiplex;
class AtscMultiplex;

/// @brief Names how a satellite signal is polarised; one frequency carries a multiplex on each.
enum class Polarisation {
    /// @brief Linear, horizontal.
    horizontal,
    /// @brief Linear, vertical.
    vertical,
    /// @brief Circular, left.
    left,
    /// @brief Circular, right.
    right,
};

/// @brief Answers one question about a multiplex, once per kind of delivery.
/// @tparam Result The type of the answer.
template <typename Result>
class MultiplexVisitor {
public:
    virtual ~MultiplexVisitor() = default;

    /// @brief Answers for a terrestrial multiplex.
    /// @param multiplex The multiplex.
    /// @return The answer.
    virtual Result visit(const TerrestrialMultiplex& multiplex) = 0;

    /// @brief Answers for a cable multiplex.
    /// @param multiplex The multiplex.
    /// @return The answer.
    virtual Result visit(const CableMultiplex& multiplex) = 0;

    /// @brief Answers for a satellite multiplex.
    /// @param multiplex The multiplex.
    /// @return The answer.
    virtual Result visit(const SatelliteMultiplex& multiplex) = 0;

    /// @brief Answers for an ATSC multiplex.
    /// @param multiplex The multiplex.
    /// @return The answer.
    virtual Result visit(const AtscMultiplex& multiplex) = 0;
};

/// @brief Represents one carrier a tuner locks to, with what its delivery needs to lock.
class Multiplex {
public:
    virtual ~Multiplex() = default;

    /// @brief Gets the carrier frequency.
    /// @return The frequency.
    [[nodiscard]] Frequency frequency() const noexcept { return frequency_; }

    /// @brief Hands the multiplex to the visitor's member for its kind.
    /// @tparam Result The type of the answer.
    /// @param visitor The visitor.
    /// @return The visitor's answer.
    template <typename Result>
    Result accept(MultiplexVisitor<Result>& visitor) const
    {
        const Dispatch<Result> dispatch{visitor};
        dispatch_to(dispatch);
        return std::move(*dispatch.result);
    }

protected:
    /// @brief Carries a typed visitor through the untyped virtual call.
    struct DispatchBase {
        virtual ~DispatchBase() = default;
        virtual void on(const TerrestrialMultiplex& multiplex) const = 0;
        virtual void on(const CableMultiplex& multiplex) const = 0;
        virtual void on(const SatelliteMultiplex& multiplex) const = 0;
        virtual void on(const AtscMultiplex& multiplex) const = 0;
    };

    /// @brief Makes a multiplex on a carrier.
    /// @param frequency The carrier frequency.
    explicit Multiplex(Frequency frequency) noexcept : frequency_(frequency) {}

    Multiplex(const Multiplex&) = default;
    Multiplex& operator=(const Multiplex&) = default;

    /// @brief Calls the dispatch member for the multiplex's own kind.
    /// @param dispatch The dispatch to call.
    virtual void dispatch_to(const DispatchBase& dispatch) const = 0;

private:
    template <typename Result>
    struct Dispatch final : DispatchBase {
        explicit Dispatch(MultiplexVisitor<Result>& target) noexcept : visitor(target) {}

        void on(const TerrestrialMultiplex& multiplex) const override { result.emplace(visitor.visit(multiplex)); }
        void on(const CableMultiplex& multiplex) const override { result.emplace(visitor.visit(multiplex)); }
        void on(const SatelliteMultiplex& multiplex) const override { result.emplace(visitor.visit(multiplex)); }
        void on(const AtscMultiplex& multiplex) const override { result.emplace(visitor.visit(multiplex)); }

        MultiplexVisitor<Result>& visitor;
        mutable std::optional<Result> result;
    };

    Frequency frequency_;
};

/// @brief Names the generation of a terrestrial broadcast.
enum class TerrestrialGeneration {
    /// @brief DVB-T.
    first,
    /// @brief DVB-T2, optionally naming a pipe.
    second,
};

/// @brief Represents a DVB-T or DVB-T2 multiplex.
class TerrestrialMultiplex final : public Multiplex {
public:
    /// @brief Makes a terrestrial multiplex.
    /// @param frequency The carrier frequency.
    /// @param bandwidth_hertz The channel bandwidth in hertz.
    /// @param plp The selected pipe, or none for automatic selection.
    /// @param generation The generation; a selected pipe always implies DVB-T2.
    TerrestrialMultiplex(Frequency frequency, std::uint32_t bandwidth_hertz, std::optional<Plp> plp,
        TerrestrialGeneration generation = TerrestrialGeneration::first) noexcept
        : Multiplex(frequency), bandwidth_hertz_(bandwidth_hertz), plp_(plp),
          generation_(plp ? TerrestrialGeneration::second : generation)
    {
    }

    /// @brief Gets the channel bandwidth.
    /// @return The bandwidth in hertz.
    [[nodiscard]] std::uint32_t bandwidth_hertz() const noexcept { return bandwidth_hertz_; }

    /// @brief Gets the pipe a second-generation multiplex is read from.
    /// @return The pipe, or none when not selected.
    [[nodiscard]] std::optional<Plp> plp() const noexcept { return plp_; }

    /// @brief Gets whether the multiplex is DVB-T or DVB-T2.
    [[nodiscard]] TerrestrialGeneration generation() const noexcept { return generation_; }

protected:
    void dispatch_to(const DispatchBase& dispatch) const override { dispatch.on(*this); }

private:
    std::uint32_t bandwidth_hertz_;
    std::optional<Plp> plp_;
    TerrestrialGeneration generation_;
};

/// @brief Represents a DVB-C multiplex.
class CableMultiplex final : public Multiplex {
public:
    /// @brief Makes a cable multiplex.
    /// @param frequency The carrier frequency.
    /// @param symbol_rate The symbol rate in symbols per second.
    CableMultiplex(Frequency frequency, std::uint32_t symbol_rate) noexcept : Multiplex(frequency), symbol_rate_(symbol_rate) {}

    /// @brief Gets the symbol rate.
    /// @return The rate in symbols per second.
    [[nodiscard]] std::uint32_t symbol_rate() const noexcept { return symbol_rate_; }

protected:
    void dispatch_to(const DispatchBase& dispatch) const override { dispatch.on(*this); }

private:
    std::uint32_t symbol_rate_;
};

/// @brief Represents a DVB-S or DVB-S2 multiplex on a transponder.
class SatelliteMultiplex final : public Multiplex {
public:
    /// @brief Makes a satellite multiplex.
    /// @param frequency The transponder frequency, before any block converter.
    /// @param polarisation The polarisation it is sent on.
    /// @param symbol_rate The symbol rate in symbols per second.
    /// @param second_generation Whether it is DVB-S2.
    SatelliteMultiplex(Frequency frequency, Polarisation polarisation, std::uint32_t symbol_rate, bool second_generation) noexcept
        : Multiplex(frequency), polarisation_(polarisation), symbol_rate_(symbol_rate), second_generation_(second_generation)
    {
    }

    /// @brief Gets the polarisation.
    /// @return The polarisation.
    [[nodiscard]] Polarisation polarisation() const noexcept { return polarisation_; }

    /// @brief Gets the symbol rate.
    /// @return The rate in symbols per second.
    [[nodiscard]] std::uint32_t symbol_rate() const noexcept { return symbol_rate_; }

    /// @brief Determines whether the multiplex is of the second generation.
    /// @return `true` for DVB-S2; `false` for DVB-S.
    [[nodiscard]] bool second_generation() const noexcept { return second_generation_; }

protected:
    void dispatch_to(const DispatchBase& dispatch) const override { dispatch.on(*this); }

private:
    Polarisation polarisation_;
    std::uint32_t symbol_rate_;
    bool second_generation_;
};

/// @brief Represents a terrestrial ATSC multiplex, whose frequency says all a tuner needs.
class AtscMultiplex final : public Multiplex {
public:
    /// @brief Makes an ATSC multiplex.
    /// @param frequency The carrier frequency.
    explicit AtscMultiplex(Frequency frequency) noexcept : Multiplex(frequency) {}

protected:
    void dispatch_to(const DispatchBase& dispatch) const override { dispatch.on(*this); }
};

} // namespace qvn::domain
