#pragma once
// SPDX-License-Identifier: MPL-2.0
// docs/HostEntityTable-rationale.md

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

#include "OGSimHost/HostPort.h"
#include "OGSimSession/SessionLifecycle.h"
#include "OGSimSession/SessionTypes.h"

namespace ogsimhost
{
template <typename EntityT, HostEntityPolicy PolicyT>
class HostEntityTable
{
public:
	using Handle = typename PolicyT::Handle;
	using Held   = typename PolicyT::Held;

	HostEntityTable() = default;
	~HostEntityTable()
	{
		releaseAll();
		dropUnregisterHolds();
	}
	HostEntityTable(const HostEntityTable&) = delete;
	HostEntityTable& operator=(const HostEntityTable&) = delete;

	void queue(EntityT entity)
	{
		const uint32_t simId = entity.simId;
		m_pending.insert_or_assign(simId, std::move(entity));
	}

	void dropPending(uint32_t simId) { m_pending.erase(simId); }
	std::map<uint32_t, EntityT>& pending() { return m_pending; }

	bool registered(uint32_t simId) const { return m_registered.count(simId) != 0u; }
	bool known(uint32_t simId) const { return registered(simId) || m_pending.count(simId) != 0u || m_gone.count(simId) != 0u; }
	bool markRegistered(uint32_t simId, const Handle& handle) { return m_registered.emplace(simId, handle).second; }
	void eraseRegistered(uint32_t simId) { m_registered.erase(simId); }
	void markGone(uint32_t simId) { m_gone.insert(simId); }
	bool eraseGone(uint32_t simId) { return m_gone.erase(simId) != 0u; }

	const Handle* findHandle(uint32_t simId) const
	{
		const auto registeredEntry = m_registered.find(simId);
		return registeredEntry != m_registered.end() ? &registeredEntry->second : nullptr;
	}

	Handle handleOf(uint32_t simId) const
	{
		if (const Handle* const handle = findHandle(simId))
			return *handle;
		if (const auto pendingEntry = m_pending.find(simId); pendingEntry != m_pending.end())
			return pendingEntry->second.handle;
		return Handle{};
	}

	ogsession::EntityKey keyOf(uint32_t simId) const { return PolicyT::entityKeyOf(handleOf(simId), simId); }

	std::set<uint32_t> registeredIds() const
	{
		std::set<uint32_t> ids;
		for (const auto& entry : m_registered)
			ids.insert(entry.first);
		return ids;
	}

	template <typename FunctionT>
	void forEachRegisteredId(FunctionT&& function) const
	{
		for (const auto& entry : m_registered)
			function(entry.first);
	}

	template <typename FunctionT>
	void forEachRegistered(FunctionT&& function) const
	{
		for (const auto& entry : m_registered)
			function(entry.first, entry.second);
	}

	void hold(uint32_t simId, const Handle& handle)
	{
		release(simId);
		m_held.emplace(simId, PolicyT::hold(handle));
	}

	void release(uint32_t simId)
	{
		const auto heldEntry = m_held.find(simId);
		if (heldEntry == m_held.end())
			return;
		PolicyT::release(heldEntry->second);
		m_held.erase(heldEntry);
	}

	void releaseAll()
	{
		for (auto& entry : m_held)
			PolicyT::release(entry.second);
		m_held.clear();
	}

	bool holds(uint32_t simId) const { return m_held.count(simId) != 0u; }

	void holdUntilUnregistered(uint32_t simId, const Handle& handle) { m_unregistering.hold(simId, PolicyT::hold(handle)); }

	template <typename ReleaseF>
	bool releaseOldestUnregistered(uint32_t simId, ReleaseF&& releaseBodies)
	{
		return m_unregistering.releaseOldest(simId, [&releaseBodies](uint32_t id, Held& held)
		{
			releaseBodies(id, std::as_const(held));
			PolicyT::release(held);
		});
	}

	template <typename ReleaseF>
	void releaseAllUnregistered(ReleaseF&& releaseBodies)
	{
		m_unregistering.releaseAll([&releaseBodies](uint32_t id, Held& held)
		{
			releaseBodies(id, std::as_const(held));
			PolicyT::release(held);
		});
	}

	std::size_t heldUntilUnregistered(uint32_t simId) const { return m_unregistering.heldCount(simId); }

	void forget()
	{
		m_registered.clear();
		m_gone.clear();
		releaseAll();
		dropUnregisterHolds();
	}

	void countRefusal() { ++m_refusals; }
	uint32_t refusals() const { return m_refusals; }

private:
	void dropUnregisterHolds()
	{
		m_unregistering.releaseAll([](uint32_t, Held& held) { PolicyT::release(held); });
	}

	std::map<uint32_t, EntityT>               m_pending;
	std::map<uint32_t, Handle>                m_registered;
	std::set<uint32_t>                        m_gone;
	std::map<uint32_t, Held>                  m_held;
	ogsession::SessionHeldForUnregister<Held> m_unregistering;
	uint32_t                                  m_refusals = 0u;
};
} // namespace ogsimhost
