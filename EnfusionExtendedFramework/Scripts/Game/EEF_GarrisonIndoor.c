// ============================================================
// EEF_GarrisonIndoor.c
// Enfusion Extended Framework - Garrison: patrols inside a building
//
// One group walks between standing spots on every floor of one building.
// The spots come from EEF_GarrisonScanner.FindInteriors. When the patrol
// starts, each is checked against the AI navigation mesh and those off it
// are left out.
//
// A waypoint counts as reached by distance along the ground only, so a point
// on the floor above would be "reached" from underneath. Arrival is judged
// here instead, by distance along the ground and height.
//
// Experimental: whether AI can use a building's stairs depends on its
// navigation mesh. With Debug on, the log says what was reached.
// ============================================================

//! One group walking the floors of one building
class EEF_GarrisonIndoorPatrol
{
	protected static const int TILE_WAIT_TICKS = 20;		//! How long to wait for the navigation mesh to load
	protected static const float LEG_LIMIT_MS = 60000;		//! A point not reached in this time is skipped
	protected static const float REISSUE_AFTER_MS = 3000;
	protected static const float ARRIVE_ACROSS = 1.5;
	protected static const float ARRIVE_UPDOWN = 1.2;
	protected static const int POINTS_PER_FLOOR = 4;

	// Settings: set before Spawn()
	int m_iNumber;
	bool m_bDebug;
	EMovementType m_eSpeed;
	ResourceName m_sWaypointPrefab;

	SCR_AIGroup m_Group;
	ref array<IEntity> m_aMembers = {};

	protected BaseWorld m_World;
	protected ref EEF_GarrisonInterior m_Interior;
	protected ref array<vector> m_aRoute = {};
	protected ref array<int> m_aRouteFloors = {};
	protected ref array<int> m_aFloorsReached = {};
	protected AIWaypoint m_Waypoint;
	protected AIWaypoint m_Spent;			//! The last one finished with
	protected bool m_bRouted;
	protected int m_iTicksWaited;
	protected int m_iTarget;
	protected int m_iReached;				//! Points reached this lap
	protected float m_fLegStarted;			//! World time in ms

	//------------------------------------------------------------------------------------------------
	//! Puts the soldiers on a spot on the building's lowest floor. They set off once the navigation
	//! mesh has been checked.
	bool Spawn(BaseWorld world, EEF_GarrisonInterior interior, ResourceName groupPrefab, array<ResourceName> characters, int size, float chase)
	{
		m_World = world;
		m_Interior = interior;

		int first = -1;
		foreach (int i, int level : interior.m_aFloors)
		{
			if (level == 0)
			{
				first = i;
				break;
			}
		}

		if (first < 0)
			return false;

		Resource groupResource = Resource.Load(groupPrefab);
		if (!groupResource.IsValid())
			return false;

		vector start = interior.m_aPoints[first];
		EntitySpawnParams params = new EntitySpawnParams();
		params.TransformMode = ETransformMode.WORLD;
		Math3D.MatrixIdentity4(params.Transform);
		params.Transform[3] = start;

		SCR_AIGroup.IgnoreSpawning(true);
		m_Group = SCR_AIGroup.Cast(GetGame().SpawnEntityPrefab(groupResource, world, params));
		SCR_AIGroup.IgnoreSpawning(false);
		if (!m_Group)
			return false;

		for (int member = 0; member < size; member++)
		{
			Resource characterResource = Resource.Load(characters.GetRandomElement());
			if (!characterResource.IsValid())
				continue;

			// Close together: there is only known to be room at the spot itself
			float aside = member;
			params.Transform[3] = start + Vector(aside * 0.4, 0.05, 0);
			IEntity character = GetGame().SpawnEntityPrefab(characterResource, world, params);
			if (!character)
				continue;

			if (m_aMembers.IsEmpty())
			{
				FactionAffiliationComponent affiliation = FactionAffiliationComponent.Cast(character.FindComponent(FactionAffiliationComponent));
				if (affiliation)
					m_Group.SetFaction(affiliation.GetAffiliatedFaction());
			}

			if (!m_Group.AddAIEntityToGroup(character))
			{
				SCR_EntityHelper.DeleteEntityAndChildren(character);
				continue;
			}

			m_aMembers.Insert(character);
		}

		if (m_aMembers.IsEmpty())
		{
			SCR_EntityHelper.DeleteEntityAndChildren(m_Group);
			m_Group = null;
			return false;
		}

		SCR_AIGroupUtilityComponent utility = SCR_AIGroupUtilityComponent.Cast(m_Group.FindComponent(SCR_AIGroupUtilityComponent));
		if (utility)
			utility.SetMaxAutonomousDistance(chase);

		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! Call often (about twice a second)
	void Tick()
	{
		IEntity leader = GetLeader();
		if (!m_Group || !leader)
			return;

		if (!m_bRouted)
		{
			if (!PlanRoute(leader.GetOrigin()))
				return;

			m_bRouted = true;
			if (m_aRoute.Count() >= 2)
				Issue();

			return;
		}

		if (m_aRoute.Count() < 2)
			return;

		vector at = leader.GetOrigin();
		vector target = m_aRoute[m_iTarget];
		float across = vector.DistanceXZ(at, target);
		float up = target[1] - at[1];
		float taken = m_World.GetWorldTime() - m_fLegStarted;

		if (across <= ARRIVE_ACROSS && Math.AbsFloat(up) <= ARRIVE_UPDOWN)
		{
			m_iReached++;
			if (!m_aFloorsReached.Contains(m_aRouteFloors[m_iTarget]))
				m_aFloorsReached.Insert(m_aRouteFloors[m_iTarget]);

			if (m_bDebug)
				Print(string.Format("[EEF Garrison] Indoor patrol %1 reached point %2 on floor %3 after %4 s", m_iNumber, m_iTarget, m_aRouteFloors[m_iTarget] + 1, Math.Round(taken / 1000)), LogLevel.NORMAL);

			Advance();
			return;
		}

		if (taken > LEG_LIMIT_MS)
		{
			if (m_bDebug)
				Print(string.Format("[EEF Garrison] Indoor patrol %1 could not reach point %2 on floor %3: stopped %4 m away along the ground, point is %5 m above", m_iNumber, m_iTarget, m_aRouteFloors[m_iTarget] + 1, across, up), LogLevel.WARNING);

			Advance();
			return;
		}

		// The game may have counted the waypoint done from the floor above or below
		if (taken > REISSUE_AFTER_MS && !IsHeld(m_Waypoint))
		{
			float started = m_fLegStarted;
			Issue();
			m_fLegStarted = started;
		}
	}

	//------------------------------------------------------------------------------------------------
	void Report()
	{
		IEntity leader = GetLeader();
		if (!leader)
		{
			Print(string.Format("[EEF Garrison] Indoor patrol %1: nobody left alive", m_iNumber), LogLevel.NORMAL);
			return;
		}

		if (!m_bRouted || m_aRoute.Count() < 2)
			return;

		vector at = leader.GetOrigin();
		vector target = m_aRoute[m_iTarget];
		Print(string.Format("[EEF Garrison] Indoor patrol %1: on floor %2 at %3, %4 m along the ground and %5 m up to point %6", m_iNumber, FloorAt(at[1]) + 1, at, Math.Round(vector.DistanceXZ(at, target)), target[1] - at[1], m_iTarget), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	//! \param cleanup true also removes the soldiers
	void Dismiss(bool cleanup)
	{
		if (!cleanup)
			return;

		foreach (IEntity member : m_aMembers)
		{
			if (member)
				SCR_EntityHelper.DeleteEntityAndChildren(member);
		}

		if (m_Group)
			SCR_EntityHelper.DeleteEntityAndChildren(m_Group);

		if (m_Waypoint)
			SCR_EntityHelper.DeleteEntityAndChildren(m_Waypoint);

		if (m_Spent)
			SCR_EntityHelper.DeleteEntityAndChildren(m_Spent);
	}

	//------------------------------------------------------------------------------------------------
	//! Keeps the spots on the navigation mesh and puts some from each floor in walking order.
	//! \return false while the mesh is still loading
	protected bool PlanRoute(vector from)
	{
		AIPathfindingComponent pathfinding = AIPathfindingComponent.Cast(m_Group.FindComponent(AIPathfindingComponent));
		NavmeshWorldComponent navmesh;
		if (pathfinding)
			navmesh = pathfinding.GetNavmeshComponent();

		if (navmesh && m_iTicksWaited < TILE_WAIT_TICKS)
		{
			bool waiting;
			foreach (vector spot : m_Interior.m_aPoints)
			{
				if (navmesh.IsTileLoaded(spot))
					continue;

				if (!navmesh.IsTileRequested(spot))
					navmesh.LoadTileIn(spot);

				waiting = true;
			}

			if (waiting)
			{
				m_iTicksWaited++;
				return false;
			}
		}

		if (!pathfinding)
			Print(string.Format("[EEF Garrison] Indoor patrol %1: the group cannot query the navigation mesh, using every spot", m_iNumber), LogLevel.WARNING);

		int floors = m_Interior.m_aFloorHeights.Count();
		for (int level = 0; level < floors; level++)
		{
			array<vector> usable = {};
			int found;
			found = 0;
			foreach (int i, vector point : m_Interior.m_aPoints)
			{
				if (m_Interior.m_aFloors[i] != level)
					continue;

				found++;
				if (!pathfinding)
				{
					usable.Insert(point);
					continue;
				}

				vector onMesh;
				if (!pathfinding.GetClosestPositionOnNavmesh(point, "0.6 0.9 0.6", onMesh))
					continue;

				if (vector.DistanceXZ(point, onMesh) > 0.9 || Math.AbsFloat(point[1] - onMesh[1]) > 0.9)
					continue;

				usable.Insert(onMesh);
			}

			if (m_bDebug)
				Print(string.Format("[EEF Garrison] Indoor patrol %1: floor %2 (%3 m up), %4 of %5 spots on the navigation mesh", m_iNumber, level + 1, m_Interior.m_aFloorHeights[level] - m_Interior.m_aFloorHeights[0], usable.Count(), found), LogLevel.NORMAL);

			AddFloorToRoute(usable, level, from);
		}

		if (m_aRoute.Count() < 2)
			Print(string.Format("[EEF Garrison] Indoor patrol %1: fewer than two spots in %2 are on the navigation mesh, so it stays put", m_iNumber, m_Interior.m_sName), LogLevel.WARNING);
		else if (m_bDebug)
			Print(string.Format("[EEF Garrison] Indoor patrol %1: route of %2 points in %3", m_iNumber, m_aRoute.Count(), m_Interior.m_sName), LogLevel.NORMAL);

		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! Picks spots spread across a floor and adds them to the route, nearest first
	//! \param from where the patrol comes from; left at the last point added
	protected void AddFloorToRoute(array<vector> usable, int level, inout vector from)
	{
		array<vector> picked = {};
		while (!usable.IsEmpty() && picked.Count() < POINTS_PER_FLOOR)
		{
			// First the spot nearest the way in, then each time the one furthest from those picked
			int best;
			float bestScore = -float.MAX;
			foreach (int i, vector spot : usable)
			{
				float score = -vector.Distance(spot, from);
				if (!picked.IsEmpty())
				{
					score = float.MAX;
					foreach (vector taken : picked)
						score = Math.Min(score, vector.Distance(spot, taken));
				}

				if (score > bestScore)
				{
					bestScore = score;
					best = i;
				}
			}

			// Anything this close to a picked spot adds nothing
			if (!picked.IsEmpty() && bestScore < 2)
				break;

			picked.Insert(usable[best]);
			usable.Remove(best);
		}

		while (!picked.IsEmpty())
		{
			int nearest;
			float closest = float.MAX;
			foreach (int number, vector next : picked)
			{
				float distance = vector.Distance(next, from);
				if (distance < closest)
				{
					closest = distance;
					nearest = number;
				}
			}

			from = picked[nearest];
			m_aRoute.Insert(from);
			m_aRouteFloors.Insert(level);
			picked.Remove(nearest);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void Advance()
	{
		m_iTarget = (m_iTarget + 1) % m_aRoute.Count();
		if (m_iTarget == 0)
		{
			if (m_bDebug)
			{
				string floors;
				m_aFloorsReached.Sort();
				foreach (int level : m_aFloorsReached)
					floors += string.Format("%1 ", level + 1);

				Print(string.Format("[EEF Garrison] Indoor patrol %1 finished a lap: %2 of %3 points reached, on floors: %4", m_iNumber, m_iReached, m_aRoute.Count(), floors), LogLevel.NORMAL);
			}

			m_iReached = 0;
			m_aFloorsReached.Clear();
		}

		Issue();
	}

	//------------------------------------------------------------------------------------------------
	//! Gives the group a waypoint at the current target, in place of the one before
	protected void Issue()
	{
		Resource resource = Resource.Load(m_sWaypointPrefab);
		if (!resource.IsValid())
		{
			Print("[EEF Garrison] ERROR: Could not load the patrol waypoint prefab.", LogLevel.ERROR);
			return;
		}

		EntitySpawnParams params = new EntitySpawnParams();
		params.TransformMode = ETransformMode.WORLD;
		Math3D.MatrixIdentity4(params.Transform);
		params.Transform[3] = m_aRoute[m_iTarget];
		AIWaypoint waypoint = AIWaypoint.Cast(GetGame().SpawnEntityPrefab(resource, m_World, params));
		if (!waypoint)
			return;

		// Too small for the game to finish it from another floor; arrival is judged in Tick()
		waypoint.SetCompletionRadius(0.2);

		SCR_AIWaypoint scripted = SCR_AIWaypoint.Cast(waypoint);
		if (scripted)
		{
			scripted.AddSetting(SCR_AIGroupCharactersMovementSpeedSetting.Create(SCR_EAISettingOrigin.WAYPOINT, m_eSpeed));
			scripted.AddSetting(SCR_AIGroupFormationSetting.Create(SCR_EAISettingOrigin.WAYPOINT, SCR_EAIGroupFormation.Column));
		}

		if (IsHeld(m_Waypoint))
			m_Group.RemoveWaypoint(m_Waypoint);

		// Kept until the next one is replaced: the group may still be letting go of it
		if (m_Spent)
			SCR_EntityHelper.DeleteEntityAndChildren(m_Spent);

		m_Spent = m_Waypoint;
		m_Waypoint = waypoint;
		m_Group.AddWaypoint(waypoint);
		m_fLegStarted = m_World.GetWorldTime();
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsHeld(AIWaypoint waypoint)
	{
		if (!waypoint || !m_Group)
			return false;

		array<AIWaypoint> held = {};
		m_Group.GetWaypoints(held);
		return held.Contains(waypoint);
	}

	//------------------------------------------------------------------------------------------------
	//! The first soldier still alive
	protected IEntity GetLeader()
	{
		foreach (IEntity member : m_aMembers)
		{
			if (!member)
				continue;

			SCR_CharacterDamageManagerComponent damage = SCR_CharacterDamageManagerComponent.Cast(member.FindComponent(SCR_CharacterDamageManagerComponent));
			if (!damage || damage.GetState() != EDamageState.DESTROYED)
				return member;
		}

		return null;
	}

	//------------------------------------------------------------------------------------------------
	//! Floor a height belongs to, counting from 0
	protected int FloorAt(float height)
	{
		int level;
		foreach (int i, float floorHeight : m_Interior.m_aFloorHeights)
		{
			if (height > floorHeight - 1.2)
				level = i;
		}

		return level;
	}
}
