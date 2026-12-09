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
#include "leq.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "abstract/data.h"

namespace math {

namespace {
// enough one-second leaves for the longest window (120 min = 7200 s -> 2^13 = 8192)
std::size_t treeDepth(std::size_t maxSize)
{
    return static_cast<std::size_t>(std::ceil(std::log2(static_cast<double>(maxSize))));
}
}

Leq::Leq() : m_integration((*m_timeMap.rbegin()).first, treeDepth((*m_timeMap.rbegin()).first))
{

}

void Leq::update(const Abstract::Data *source, unsigned int sampleRate, Weighting::Curve curve,
                 std::int64_t elapsedMs)
{
    if (!source) {
        return;
    }
    if (source != m_lastSource || curve != m_lastCurve) {
        m_lastSource = source;
        m_lastCurve  = curve;
        reset();
    }

    auto seconds = static_cast<std::size_t>(std::max<std::int64_t>(1, std::llround(elapsedMs / 1000.0)));
    seconds = std::min(seconds, size());

    double sum = 0;
    std::uint64_t count = 0;
    if (source->cumulativeEnergy(curve, sum, count)) {
        addCumulativeEnergy(sum, count, sampleRate ? 0 : seconds, sampleRate);
    } else {
        // no running totals: the Slow meter is a 1 s average, so one reading per second covers the signal
        const float level = source->level(curve, Meter::Slow);
        addMeanSquare(std::isfinite(level) ? std::pow(10.0, level / 10.0) : 0.0, seconds);
    }
}

void Leq::addOneSecondValue(const float value)
{
    if (!std::isfinite(value)) {
        addMeanSquare(0);
        return;
    }
    addMeanSquare(std::pow(10.0, value / 10.0));
}

void Leq::addMeanSquare(double meanSquare, std::size_t seconds)
{
    if (!std::isfinite(meanSquare) || meanSquare < 0) {
        meanSquare = 0;
    }
    seconds = std::min(std::max<std::size_t>(seconds, 1), size());
    for (std::size_t i = 0; i < seconds; ++i) {
        m_integration.add_value(static_cast<float>(meanSquare));
        if (m_filled < size()) {
            ++m_filled;
        }
    }
}

bool Leq::addCumulativeEnergy(double sum, std::uint64_t count, std::size_t seconds, unsigned int sampleRate)
{
    if (!m_hasBaseline || count < m_lastCount) {
        m_hasBaseline = true;
        m_lastSum   = sum;
        m_lastCount = count;
        return false;
    }
    if (count == m_lastCount) {
        // no new audio (source stopped or stalled): don't advance the window
        return false;
    }
    const auto samples = count - m_lastCount;
    double meanSquare = (sum - m_lastSum) / static_cast<double>(samples);
    m_lastSum   = sum;
    m_lastCount = count;
    if (seconds == 0) {
        seconds = sampleRate ? static_cast<std::size_t>(std::llround(static_cast<double>(samples) / sampleRate)) : 1;
    }
    addMeanSquare(meanSquare, seconds);
    return true;
}

void Leq::reset()
{
    m_integration.reset();
    m_filled = 0;
    m_hasBaseline = false;
    m_lastSum = 0;
    m_lastCount = 0;
}

QVariant Leq::availableTimes()
{
    QStringList typeList;
    for (const auto &type : m_timeMap) {
        typeList << type.second;
    }
    typeList.sort();
    return typeList;
}

QString Leq::timeName() const
{
    return m_timeMap.at(m_integration.size());
}

void Leq::setTime(const QString &time)
{
    auto it = std::find_if(m_timeMap.begin(), m_timeMap.end(), [time](const auto & el) {
        return el.second == time;
    });

    if (it != m_timeMap.end()) {
        m_integration.setSize(it->first);
        m_filled = 0;
    }
}

std::size_t Leq::size() const
{
    return m_integration.size();
}

std::size_t Leq::filled() const
{
    return m_filled;
}

bool Leq::valid() const
{
    return m_filled > 0;
}

float Leq::value() const
{
    if (!valid()) {
        return -std::numeric_limits<float>::infinity();
    }
    return 10.f * std::log10(m_integration.value() / static_cast<float>(m_filled));
}

const std::map<std::size_t, QString> Leq::m_timeMap = {
    {   1 * 60, "  1 min" },
    {   5 * 60, "  5 min" },
    {  10 * 60, " 10 min" },
    {  15 * 60, " 15 min" },
    {  30 * 60, " 30 min" },
    {  60 * 60, " 60 min" },
    { 120 * 60, "120 min" },
};

} // namespace math
