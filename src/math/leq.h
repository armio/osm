/**
 *  OSM
 *  Copyright (C) 2023  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef MATH_LEQ_H
#define MATH_LEQ_H

#include <cstdint>
#include <unordered_map>
#include <QVariant>
#include "math/integration_tree.h"
#include "math/weighting.h"

namespace Abstract {
struct Data;
}

namespace math {

/**
 * Sliding-window equivalent continuous level.
 *
 * The window is a ring of one-second mean-square values. Until the window is full,
 * value() is the energy average over the seconds collected so far (like a sound level
 * meter's running Leq), not over the whole window length.
 */
class Leq
{
public:
    Leq();

    //! Feed one tick (about once a second) from a source. Uses the source's running energy
    //! totals when it has them, so every sample is integrated and the number of 1 s slots
    //! comes from the audio duration (sampleRate); otherwise falls back to its 1-second (Slow)
    //! level and the wall time elapsedMs. Switching source or curve restarts the window.
    void update(const Abstract::Data *source, unsigned int sampleRate, Weighting::Curve curve,
                std::int64_t elapsedMs);

    //! add one second given as level in dB (10*log10 of mean square)
    void addOneSecondValue(const float value);
    //! add a mean-square value covering the given number of seconds
    void addMeanSquare(double meanSquare, std::size_t seconds = 1);
    //! add the difference between two readings of running energy totals
    //! returns false when there is no new audio or the totals restarted
    //! seconds = 0: derive the duration from the sample count and sampleRate
    bool addCumulativeEnergy(double sum, std::uint64_t count, std::size_t seconds = 1,
                             unsigned int sampleRate = 0);

    void reset();

    static QVariant availableTimes();
    QString timeName() const;
    void setTime(const QString &time);
    std::size_t size() const;
    //! seconds collected in the current window, at most size()
    std::size_t filled() const;

    //! dB; -infinity until the first second has been collected
    float value() const;
    bool valid() const;

private:
    integration_tree m_integration;
    std::size_t m_filled = 0;

    bool          m_hasBaseline = false;
    double        m_lastSum     = 0;
    std::uint64_t m_lastCount   = 0;

    const Abstract::Data *m_lastSource = nullptr;
    Weighting::Curve      m_lastCurve  = Weighting::Z;

    static const std::map<std::size_t, QString> m_timeMap;
};

} // namespace math

#endif // MATH_LEQ_H
