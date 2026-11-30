// ============================================================
// EEF_GarrisonComponent.c
// Enfusion Extended Framework - Garrison
//
// Attach to an EEF_GarrisonProbeEntity (its radius and settings are used, so
// the editor preview matches), or to a SCR_BaseTriggerEntity, whose sphere is
// the zone. On start the zone is scanned (EEF_GarrisonScanner) for places to stand: built-in sentry
// posts, compound entries, doorways, windows and roofs. A random number of
// them get one soldier each.
//
// Every soldier is his own group, so nobody forms up on a leader, and holds a
// small Defend waypoint on his post. A group with a Defend waypoint only goes
// after targets inside its radius, so he is not drawn off to a fight outside.
//
// Start automatically, or with EEF_ScenarioFrameworkActionStartGarrison /
// StopGarrison. Runs on the server only.
//
// Patrols: each compound can have patrols, each one group of a few soldiers,
// walking either a loop just inside its walls or between random points in it.
// Patrols are not pinned and only go a short way after what they notice.
//
// Indoor patrols (experimental, EEF_GarrisonIndoor.c): a group walking the
// floors of one building.
//
// Not built yet: choosing posts well, roles.
// ============================================================

//! Where a patrol walks
enum EEF_EGarrisonPatrolRoute
{
	PERIMETER,	//! A loop just inside the compound's walls
	RANDOM		//! Between random points in the compound
}

[BaseContainerProps()]
class EEF_GarrisonCharacterSlot
{
	[Attribute("", UIWidgets.ResourcePickerThumbnail, "One soldier: a character prefab, not a group.", "et")]
	ResourceName m_sCharacterPrefab;
}

//! One soldier placed by a garrison
class EEF_GarrisonGuard
{
	IEntity m_Character;
	SCR_AIGroup m_Group;
	AIWaypoint m_Waypoint;
	vector m_vPost;
	EEF_EGarrisonPostType m_eType;
	bool m_bPinned;
}

//! One patrol group walking a compound
class EEF_GarrisonPatrol
{
	SCR_AIGroup m_Group;
	ref array<IEntity> m_aMembers = {};
	ref array<vector> m_aRoute = {};
	int m_iCompound;
	ref array<AIWaypoint> m_aQueue = {};	//! Waypoints the group holds, the one being walked first
	ref array<int> m_aTargets = {};			//! Route point of each of those
	AIWaypoint m_Spent;						//! The last one finished with
	int m_iLastQueued;						//! Route point queued most recently
	float m_fLegStarted;					//! World time in ms
}

[ComponentEditorProps(category: "EEF/Garrison", description: "EEF Garrison - attach to an EEF_GarrisonProbeEntity or a SCR_BaseTriggerEntity. Finds guard positions inside the radius and puts one soldier on each.")]
class EEF_GarrisonComponentClass : ScriptComponentClass {}

class EEF_GarrisonComponent : ScriptComponent
{
	//--- Who
	[Attribute("", UIWidgets.Object, "Soldiers to choose from. One is picked at random for each post.")]
	protected ref array<ref EEF_GarrisonCharacterSlot> m_aCharacters;

	[Attribute("6", UIWidgets.EditBox, "Fewest soldiers to place.")]
	protected int m_iMinGuards;

	[Attribute("10", UIWidgets.EditBox, "Most soldiers to place.")]
	protected int m_iMaxGuards;

	//--- Where
	[Attribute("3", UIWidgets.Slider, "Closest two soldiers may be placed, in metres.", "1 20 0.5")]
	protected float m_fSpacing;

	[Attribute("0", UIWidgets.CheckBox, "Only place soldiers inside compounds. The zone must still reach past all their walls. On a probe, its own Compounds Only setting also applies.")]
	protected bool m_bCompoundsOnly;

	[Attribute("1", UIWidgets.CheckBox, "Use the sentry posts built into guard towers, guard houses and the like.")]
	protected bool m_bSentryPosts;

	[Attribute("1", UIWidgets.CheckBox, "Use posts beside compound entries and gates.")]
	protected bool m_bEntryPosts;

	[Attribute("1", UIWidgets.CheckBox, "Use posts beside outside doors.")]
	protected bool m_bDoorPosts;

	[Attribute("1", UIWidgets.CheckBox, "Use window posts.")]
	protected bool m_bWindowPosts;

	[Attribute("1", UIWidgets.CheckBox, "Use roof posts.")]
	protected bool m_bRoofPosts;

	[Attribute("0", UIWidgets.CheckBox, "Use posts beside inside doors.")]
	protected bool m_bInsideDoorPosts;

	//--- Behaviour
	[Attribute("2", UIWidgets.Slider, "Radius of each soldier's Defend waypoint. He will not go after anything outside it.", "0.5 30 0.5")]
	protected float m_fHoldRadius;

	[Attribute("{93291E72AC23930F}Prefabs/AI/Waypoints/AIWaypoint_Defend.et", UIWidgets.ResourcePickerThumbnail, "Defend waypoint given to each soldier.", "et")]
	protected ResourceName m_sWaypointPrefab;

	[Attribute("1", UIWidgets.CheckBox, "Start when the mission starts. Turn off to start with the Start Garrison action.")]
	protected bool m_bAutoActivate;

	[Attribute("0", UIWidgets.CheckBox, "Keep the soldiers fully simulated with no player near. Costs performance.")]
	protected bool m_bKeepActive;

	//--- Pinned: will not walk off the post, even in a fight, but still gets away from grenades and vehicles
	[Attribute("0", UIWidgets.CheckBox, "Pin soldiers on built-in sentry posts (towers, guard houses).", category: "Pinned")]
	protected bool m_bPinSentry;

	[Attribute("0", UIWidgets.CheckBox, "Pin soldiers beside compound entries and gates.", category: "Pinned")]
	protected bool m_bPinEntry;

	[Attribute("0", UIWidgets.CheckBox, "Pin soldiers beside outside doors.", category: "Pinned")]
	protected bool m_bPinDoor;

	[Attribute("0", UIWidgets.CheckBox, "Pin soldiers at windows.", category: "Pinned")]
	protected bool m_bPinWindow;

	[Attribute("0", UIWidgets.CheckBox, "Pin soldiers on roofs.", category: "Pinned")]
	protected bool m_bPinRoof;

	[Attribute("0", UIWidgets.CheckBox, "Pin soldiers beside inside doors.", category: "Pinned")]
	protected bool m_bPinInsideDoor;

	//--- Patrols
	[Attribute("1", UIWidgets.EditBox, "Patrols walking inside each compound found. 0 for none.", category: "Patrols")]
	protected int m_iPatrolsPerCompound;

	[Attribute("2", UIWidgets.Slider, "Soldiers in each patrol.", "1 6 1", category: "Patrols")]
	protected int m_iPatrolSize;

	[Attribute("0", UIWidgets.ComboBox, "Round the inside of the walls, or between random points.", "", ParamEnumArray.FromEnum(EEF_EGarrisonPatrolRoute), category: "Patrols")]
	protected EEF_EGarrisonPatrolRoute m_ePatrolRoute;

	[Attribute("1", UIWidgets.ComboBox, "Patrol pace.", "", ParamEnumArray.FromEnum(EMovementType), category: "Patrols")]
	protected EMovementType m_ePatrolSpeed;

	[Attribute("2", UIWidgets.Slider, "How close a patrol must get to a route point before moving on, in metres.", "0.5 8 0.5", category: "Patrols")]
	protected float m_fPatrolArrive;

	[Attribute("30", UIWidgets.Slider, "How far a patrol will go after something it notices, in metres.", "0 200 5", category: "Patrols")]
	protected float m_fPatrolChase;

	[Attribute("{750A8D1695BD6998}Prefabs/AI/Waypoints/AIWaypoint_Move.et", UIWidgets.ResourcePickerThumbnail, "Move waypoint used by patrols.", "et", category: "Patrols")]
	protected ResourceName m_sPatrolWaypoint;

	//--- Indoor patrols
	[Attribute("0", UIWidgets.EditBox, "Buildings given a patrol that walks their floors and rooms, those with most floors first. 0 for none. Experimental: depends on the building's navigation mesh.", category: "Indoor Patrols")]
	protected int m_iIndoorPatrols;

	[Attribute("1", UIWidgets.Slider, "Soldiers in each indoor patrol.", "1 3 1", category: "Indoor Patrols")]
	protected int m_iIndoorPatrolSize;

	//--- Debug
	[Attribute("0", UIWidgets.CheckBox, "Log each spawn, and every 10 s how far each soldier is from his post.")]
	protected bool m_bDebug;

	[Attribute("0", UIWidgets.CheckBox, "Also log everything the scan finds.")]
	protected bool m_bLogScan;

	protected static const ResourceName GROUP_PREFAB = "{000CD338713F2B5A}Prefabs/AI/Groups/Group_Base.et";
	protected static const int START_DELAY_MS = 2000;		//! Lets the world finish loading
	protected static const int REPORT_INTERVAL_MS = 10000;
	protected static const int PATROL_CHECK_MS = 15000;
	protected static const float PATROL_LEG_LIMIT_MS = 150000;	//! A point not reached in this time is skipped
	protected static const int PATROL_QUEUE = 3;	//! Points handed out ahead, so a patrol need not stop for orders
	protected static const int INDOOR_TICK_MS = 500;

	protected ref array<ref EEF_GarrisonGuard> m_aGuards = {};
	protected bool m_bActive;
	protected ref array<ref EEF_GarrisonPatrol> m_aPatrols = {};
	protected ref array<ref EEF_GarrisonIndoorPatrol> m_aIndoor = {};
	protected ref EEF_GarrisonScanner m_Scanner;

	//------------------------------------------------------------------------------------------------
	override void OnPostInit(IEntity owner)
	{
		super.OnPostInit(owner);

		if (SCR_Global.IsEditMode(owner) || !Replication.IsServer())
			return;

		if (m_bAutoActivate)
			GetGame().GetCallqueue().CallLater(StartGarrison, START_DELAY_MS, false);
	}

	//------------------------------------------------------------------------------------------------
	override void OnDelete(IEntity owner)
	{
		if (GetGame() && GetGame().GetCallqueue())
		{
			GetGame().GetCallqueue().Remove(StartGarrison);
			GetGame().GetCallqueue().Remove(DebugReport);
			GetGame().GetCallqueue().Remove(CheckPatrols);
			GetGame().GetCallqueue().Remove(TickIndoorPatrols);
		}

		super.OnDelete(owner);
	}

	//------------------------------------------------------------------------------------------------
	//! Scans the zone and places a fresh set of soldiers. Does nothing while already active.
	void StartGarrison()
	{
		if (!Replication.IsServer() || m_bActive)
			return;

		ref EEF_GarrisonScanner scanner = new EEF_GarrisonScanner();
		EEF_GarrisonProbeEntity probe = EEF_GarrisonProbeEntity.Cast(GetOwner());
		SCR_BaseTriggerEntity trigger = SCR_BaseTriggerEntity.Cast(GetOwner());
		if (probe)
		{
			probe.ApplySettings(scanner);
		}
		else if (trigger && trigger.GetSphereRadius() > 0)
		{
			scanner.m_fRadius = trigger.GetSphereRadius();
		}
		else
		{
			Print("[EEF Garrison] ERROR: Attach this component to an EEF_GarrisonProbeEntity, or a SCR_BaseTriggerEntity with a sphere radius.", LogLevel.ERROR);
			return;
		}

		array<ResourceName> characters = {};
		if (m_aCharacters)
		{
			foreach (EEF_GarrisonCharacterSlot slot : m_aCharacters)
			{
				if (slot.m_sCharacterPrefab != ResourceName.Empty)
					characters.Insert(slot.m_sCharacterPrefab);
			}
		}

		if (characters.IsEmpty())
		{
			Print("[EEF Garrison] ERROR: No character prefabs set.", LogLevel.ERROR);
			return;
		}

		int started = System.GetTickCount();
		// Inside doorways are also where indoor patrols walk
		scanner.m_bInteriorDoors = m_bInsideDoorPosts || m_iIndoorPatrols > 0;
		if (m_bCompoundsOnly)
			scanner.m_bCompoundsOnly = true;

		scanner.m_bVerbose = m_bLogScan;
		scanner.Scan(GetOwner().GetWorld(), GetOwner().GetOrigin());
		int scanTime = System.GetTickCount() - started;

		int wanted = Math.RandomIntInclusive(m_iMinGuards, Math.Max(m_iMinGuards, m_iMaxGuards));
		array<EEF_GarrisonPost> chosen = {};
		ChoosePosts(scanner.m_aSpots, wanted, chosen);

		foreach (EEF_GarrisonPost post : chosen)
			SpawnGuard(post, characters.GetRandomElement());

		m_Scanner = scanner;
		if (m_iPatrolsPerCompound > 0)
		{
			SpawnPatrols(characters);
			if (!m_aPatrols.IsEmpty())
				GetGame().GetCallqueue().CallLater(CheckPatrols, PATROL_CHECK_MS, true);
		}

		if (m_iIndoorPatrols > 0)
		{
			SpawnIndoorPatrols(characters);
			if (!m_aIndoor.IsEmpty())
				GetGame().GetCallqueue().CallLater(TickIndoorPatrols, INDOOR_TICK_MS, true);
		}

		m_bActive = true;
		Print(string.Format("[EEF Garrison] %1: %2 soldiers placed of %3 wanted (scan %4 ms, radius %5 m)", GetOwner().GetName(), m_aGuards.Count(), wanted, scanTime, scanner.m_fRadius), LogLevel.NORMAL);
		Print(string.Format("[EEF Garrison] %1: %2 patrols in %3 compounds", GetOwner().GetName(), m_aPatrols.Count(), scanner.m_aCompounds.Count()), LogLevel.NORMAL);

		if (m_bDebug)
			GetGame().GetCallqueue().CallLater(DebugReport, REPORT_INTERVAL_MS, true);
	}

	//------------------------------------------------------------------------------------------------
	//! \param cleanup true also removes the soldiers
	void StopGarrison(bool cleanup = true)
	{
		if (!Replication.IsServer())
			return;

		GetGame().GetCallqueue().Remove(StartGarrison);
		GetGame().GetCallqueue().Remove(DebugReport);
		GetGame().GetCallqueue().Remove(CheckPatrols);
		GetGame().GetCallqueue().Remove(TickIndoorPatrols);

		foreach (EEF_GarrisonIndoorPatrol indoor : m_aIndoor)
			indoor.Dismiss(cleanup);

		m_aIndoor.Clear();

		foreach (EEF_GarrisonPatrol patrol : m_aPatrols)
		{
			if (patrol.m_Group)
				patrol.m_Group.GetOnWaypointCompleted().Remove(OnPatrolPointReached);

			if (!cleanup)
				continue;

			foreach (IEntity member : patrol.m_aMembers)
			{
				if (member)
					SCR_EntityHelper.DeleteEntityAndChildren(member);
			}

			if (patrol.m_Group)
				SCR_EntityHelper.DeleteEntityAndChildren(patrol.m_Group);

			foreach (AIWaypoint queued : patrol.m_aQueue)
			{
				if (queued)
					SCR_EntityHelper.DeleteEntityAndChildren(queued);
			}

			if (patrol.m_Spent)
				SCR_EntityHelper.DeleteEntityAndChildren(patrol.m_Spent);
		}

		m_aPatrols.Clear();

		if (cleanup)
		{
			foreach (EEF_GarrisonGuard guard : m_aGuards)
			{
				if (guard.m_Character)
					SCR_EntityHelper.DeleteEntityAndChildren(guard.m_Character);

				if (guard.m_Group)
					SCR_EntityHelper.DeleteEntityAndChildren(guard.m_Group);

				if (guard.m_Waypoint)
					SCR_EntityHelper.DeleteEntityAndChildren(guard.m_Waypoint);
			}
		}

		m_aGuards.Clear();
		m_bActive = false;
	}

	//------------------------------------------------------------------------------------------------
	// INDOOR PATROLS
	//------------------------------------------------------------------------------------------------
	protected void SpawnIndoorPatrols(array<ResourceName> characters)
	{
		array<ref EEF_GarrisonInterior> interiors = {};
		m_Scanner.FindInteriors(interiors);

		// Spots a guard is already standing on are no use to walk to
		foreach (EEF_GarrisonInterior interior : interiors)
		{
			for (int i = interior.m_aPoints.Count() - 1; i >= 0; i--)
			{
				foreach (EEF_GarrisonGuard guard : m_aGuards)
				{
					if (vector.Distance(guard.m_vPost, interior.m_aPoints[i]) < 0.9)
					{
						interior.m_aPoints.RemoveOrdered(i);
						interior.m_aFloors.RemoveOrdered(i);
						break;
					}
				}
			}
		}

		while (m_aIndoor.Count() < m_iIndoorPatrols && !interiors.IsEmpty())
		{
			// Most floors first, then most spots
			int best;
			best = 0;
			foreach (int number, EEF_GarrisonInterior other : interiors)
			{
				int floors = other.m_aFloorHeights.Count();
				int bestFloors = interiors[best].m_aFloorHeights.Count();
				if (floors > bestFloors || (floors == bestFloors && other.m_aPoints.Count() > interiors[best].m_aPoints.Count()))
					best = number;
			}

			ref EEF_GarrisonInterior chosen = interiors[best];
			interiors.Remove(best);
			if (chosen.m_aPoints.Count() < 2)
				continue;

			EEF_GarrisonIndoorPatrol patrol = new EEF_GarrisonIndoorPatrol();
			patrol.m_iNumber = m_aIndoor.Count() + 1;
			patrol.m_bDebug = m_bDebug;
			patrol.m_eSpeed = m_ePatrolSpeed;
			patrol.m_sWaypointPrefab = m_sPatrolWaypoint;
			if (!patrol.Spawn(GetOwner().GetWorld(), chosen, GROUP_PREFAB, characters, m_iIndoorPatrolSize, m_fPatrolChase))
				continue;

			if (m_bKeepActive)
			{
				foreach (IEntity member : patrol.m_aMembers)
					KeepActive(member);
			}

			m_aIndoor.Insert(patrol);
			if (m_bDebug)
				Print(string.Format("[EEF Garrison] Indoor patrol %1: %2 soldiers in %3 at %4, %5 floors", patrol.m_iNumber, patrol.m_aMembers.Count(), chosen.m_sName, chosen.m_Building.GetOrigin(), chosen.m_aFloorHeights.Count()), LogLevel.NORMAL);
		}

		if (m_aIndoor.IsEmpty())
			Print("[EEF Garrison] No building with enough room inside, so no indoor patrols.", LogLevel.WARNING);
	}

	//------------------------------------------------------------------------------------------------
	protected void TickIndoorPatrols()
	{
		foreach (EEF_GarrisonIndoorPatrol patrol : m_aIndoor)
			patrol.Tick();
	}

	//------------------------------------------------------------------------------------------------
	// PATROLS
	//------------------------------------------------------------------------------------------------
	protected void SpawnPatrols(array<ResourceName> characters)
	{
		if (m_Scanner.m_aCompounds.IsEmpty())
		{
			Print("[EEF Garrison] No compound found, so no patrols.", LogLevel.WARNING);
			return;
		}

		foreach (int number, EEF_GarrisonCompound compound : m_Scanner.m_aCompounds)
		{
			array<vector> route = compound.m_aPerimeter;
			if (m_ePatrolRoute == EEF_EGarrisonPatrolRoute.RANDOM)
				route = compound.m_aPatrolPoints;

			if (route.Count() < 2)
			{
				Print(string.Format("[EEF Garrison] Compound %1 has too few route points for a patrol.", number + 1), LogLevel.WARNING);
				continue;
			}

			// Several patrols in one compound start spread along the route
			for (int i = 0; i < m_iPatrolsPerCompound; i++)
				SpawnPatrol(number, route, i * route.Count() / m_iPatrolsPerCompound, characters);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void SpawnPatrol(int compound, array<vector> route, int first, array<ResourceName> characters)
	{
		Resource groupResource = Resource.Load(GROUP_PREFAB);
		if (!groupResource.IsValid())
			return;

		vector start = route[first];
		vector heading = route[(first + 1) % route.Count()] - start;
		heading[1] = 0;
		if (heading.Length() < 0.1)
			heading = vector.Forward;

		heading.Normalize();

		BaseWorld world = GetOwner().GetWorld();
		EntitySpawnParams params = new EntitySpawnParams();
		params.TransformMode = ETransformMode.WORLD;
		Math3D.DirectionAndUpMatrix(heading, vector.Up, params.Transform);
		params.Transform[3] = start;

		SCR_AIGroup.IgnoreSpawning(true);
		SCR_AIGroup group = SCR_AIGroup.Cast(GetGame().SpawnEntityPrefab(groupResource, world, params));
		SCR_AIGroup.IgnoreSpawning(false);
		if (!group)
			return;

		EEF_GarrisonPatrol patrol = new EEF_GarrisonPatrol();
		patrol.m_Group = group;
		patrol.m_iCompound = compound;
		patrol.m_iLastQueued = first;
		foreach (vector point : route)
			patrol.m_aRoute.Insert(point);

		for (int i = 0; i < m_iPatrolSize; i++)
		{
			Resource characterResource = Resource.Load(characters.GetRandomElement());
			if (!characterResource.IsValid())
				continue;

			// In file, a metre apart along the way they will set off
			float behind = i;
			params.Transform[3] = start + heading * behind + Vector(0, 0.05, 0);
			IEntity character = GetGame().SpawnEntityPrefab(characterResource, world, params);
			if (!character)
				continue;

			if (patrol.m_aMembers.IsEmpty())
			{
				FactionAffiliationComponent affiliation = FactionAffiliationComponent.Cast(character.FindComponent(FactionAffiliationComponent));
				if (affiliation)
					group.SetFaction(affiliation.GetAffiliatedFaction());
			}

			if (!group.AddAIEntityToGroup(character))
			{
				SCR_EntityHelper.DeleteEntityAndChildren(character);
				continue;
			}

			if (m_bKeepActive)
				KeepActive(character);

			patrol.m_aMembers.Insert(character);
		}

		if (patrol.m_aMembers.IsEmpty())
		{
			Print("[EEF Garrison] ERROR: Could not spawn a patrol.", LogLevel.ERROR);
			SCR_EntityHelper.DeleteEntityAndChildren(group);
			return;
		}

		SCR_AIGroupUtilityComponent utility = SCR_AIGroupUtilityComponent.Cast(group.FindComponent(SCR_AIGroupUtilityComponent));
		if (utility)
			utility.SetMaxAutonomousDistance(m_fPatrolChase);

		group.GetOnWaypointCompleted().Insert(OnPatrolPointReached);
		m_aPatrols.Insert(patrol);
		patrol.m_fLegStarted = GetGame().GetWorld().GetWorldTime();
		FillPatrolQueue(patrol);

		if (m_bDebug)
			Print(string.Format("[EEF Garrison] Patrol %1: %2 soldiers in compound %3, %4 route points", m_aPatrols.Count(), patrol.m_aMembers.Count(), compound + 1, patrol.m_aRoute.Count()), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	//! Tops a patrol's orders up to the number held ahead
	protected void FillPatrolQueue(EEF_GarrisonPatrol patrol)
	{
		int wanted = PATROL_QUEUE;
		if (wanted > patrol.m_aRoute.Count() - 1)
			wanted = patrol.m_aRoute.Count() - 1;

		while (patrol.m_Group && patrol.m_aQueue.Count() < wanted)
		{
			if (!QueuePatrolPoint(patrol))
				return;
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Adds the route point after the last one queued
	protected bool QueuePatrolPoint(EEF_GarrisonPatrol patrol)
	{
		int count = patrol.m_aRoute.Count();
		int target = (patrol.m_iLastQueued + 1) % count;
		if (m_ePatrolRoute == EEF_EGarrisonPatrolRoute.RANDOM)
			target = (patrol.m_iLastQueued + Math.RandomInt(1, count)) % count;

		Resource resource = Resource.Load(m_sPatrolWaypoint);
		if (!resource.IsValid())
		{
			Print("[EEF Garrison] ERROR: Could not load the patrol waypoint prefab.", LogLevel.ERROR);
			return false;
		}

		EntitySpawnParams params = new EntitySpawnParams();
		params.TransformMode = ETransformMode.WORLD;
		Math3D.MatrixIdentity4(params.Transform);
		params.Transform[3] = patrol.m_aRoute[target];
		AIWaypoint waypoint = AIWaypoint.Cast(GetGame().SpawnEntityPrefab(resource, GetOwner().GetWorld(), params));
		if (!waypoint)
			return false;

		waypoint.SetCompletionRadius(m_fPatrolArrive);

		// Settings must be on the waypoint before the group gets it
		SCR_AIWaypoint scripted = SCR_AIWaypoint.Cast(waypoint);
		if (scripted)
		{
			scripted.AddSetting(SCR_AIGroupCharactersMovementSpeedSetting.Create(SCR_EAISettingOrigin.WAYPOINT, m_ePatrolSpeed));
			scripted.AddSetting(SCR_AIGroupFormationSetting.Create(SCR_EAISettingOrigin.WAYPOINT, SCR_EAIGroupFormation.Column));
		}

		patrol.m_iLastQueued = target;
		patrol.m_aQueue.Insert(waypoint);
		patrol.m_aTargets.Insert(target);
		patrol.m_Group.AddWaypoint(waypoint);
		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! Retires the queued waypoint at this position, and any still ahead of it, then tops up
	protected void PatrolPointDone(EEF_GarrisonPatrol patrol, int position)
	{
		for (int i = 0; i <= position; i++)
		{
			AIWaypoint done = patrol.m_aQueue[0];
			patrol.m_aQueue.RemoveOrdered(0);
			patrol.m_aTargets.RemoveOrdered(0);

			if (i < position && patrol.m_Group)
				patrol.m_Group.RemoveWaypoint(done);

			// Kept until the next one finishes: the group may still be letting go of it
			if (patrol.m_Spent)
				SCR_EntityHelper.DeleteEntityAndChildren(patrol.m_Spent);

			patrol.m_Spent = done;
		}

		patrol.m_fLegStarted = GetGame().GetWorld().GetWorldTime();
		FillPatrolQueue(patrol);
	}

	//------------------------------------------------------------------------------------------------
	protected void OnPatrolPointReached(AIWaypoint waypoint)
	{
		foreach (EEF_GarrisonPatrol patrol : m_aPatrols)
		{
			int position = patrol.m_aQueue.Find(waypoint);
			if (position < 0)
				continue;

			PatrolPointDone(patrol, position);
			return;
		}
	}

	//------------------------------------------------------------------------------------------------
	//! A patrol that cannot reach a point would wait there for ever: move it on
	protected void CheckPatrols()
	{
		float now = GetGame().GetWorld().GetWorldTime();
		foreach (int index, EEF_GarrisonPatrol patrol : m_aPatrols)
		{
			if (!patrol.m_Group)
				continue;

			if (patrol.m_aQueue.IsEmpty())
			{
				FillPatrolQueue(patrol);
				continue;
			}

			if (now - patrol.m_fLegStarted < PATROL_LEG_LIMIT_MS)
				continue;

			if (m_bDebug)
				Print(string.Format("[EEF Garrison] Patrol %1 did not reach route point %2 in time, skipping it", index + 1, patrol.m_aTargets[0]), LogLevel.WARNING);

			patrol.m_Group.RemoveWaypoint(patrol.m_aQueue[0]);
			PatrolPointDone(patrol, 0);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void ReportPatrols()
	{
		foreach (int index, EEF_GarrisonPatrol patrol : m_aPatrols)
		{
			int alive;
			alive = 0;
			vector at;
			foreach (IEntity member : patrol.m_aMembers)
			{
				if (!IsAlive(member))
					continue;

				if (alive == 0)
					at = member.GetOrigin();

				alive++;
			}

			if (alive == 0 || patrol.m_aTargets.IsEmpty())
				continue;

			string where = "inside";
			if (!m_Scanner.IsInCompound(at, patrol.m_iCompound))
				where = "OUTSIDE";

			Print(string.Format("[EEF Garrison] Patrol %1: %2 alive, %3 compound %4, %5 m from route point %6", index + 1, alive, where, patrol.m_iCompound + 1, Math.Round(vector.DistanceXZ(at, patrol.m_aRoute[patrol.m_aTargets[0]])), patrol.m_aTargets[0]), LogLevel.NORMAL);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsAlive(IEntity character)
	{
		if (!character)
			return false;

		SCR_CharacterDamageManagerComponent damage = SCR_CharacterDamageManagerComponent.Cast(character.FindComponent(SCR_CharacterDamageManagerComponent));
		return !damage || damage.GetState() != EDamageState.DESTROYED;
	}

	//------------------------------------------------------------------------------------------------
	//! Takes one post of each allowed kind in turn, so a garrison is a mix, until enough are chosen
	protected void ChoosePosts(array<ref EEF_GarrisonPost> posts, int wanted, array<EEF_GarrisonPost> chosen)
	{
		// Most important kind first
		array<EEF_EGarrisonPostType> order = {};
		if (m_bSentryPosts)
			order.Insert(EEF_EGarrisonPostType.SENTRY);

		if (m_bEntryPosts)
			order.Insert(EEF_EGarrisonPostType.GATE);

		if (m_bDoorPosts)
			order.Insert(EEF_EGarrisonPostType.ENTRY);

		if (m_bWindowPosts)
			order.Insert(EEF_EGarrisonPostType.WINDOW_GOOD);

		if (m_bRoofPosts)
			order.Insert(EEF_EGarrisonPostType.ROOF);

		if (m_bWindowPosts)
			order.Insert(EEF_EGarrisonPostType.WINDOW_WEAK);

		if (m_bInsideDoorPosts)
			order.Insert(EEF_EGarrisonPostType.DOOR);

		bool added = true;
		while (added && chosen.Count() < wanted)
		{
			added = false;
			foreach (EEF_EGarrisonPostType type : order)
			{
				if (chosen.Count() >= wanted)
					break;

				array<EEF_GarrisonPost> candidates = {};
				foreach (EEF_GarrisonPost post : posts)
				{
					if (post.m_eType == type && IsClear(post, chosen))
						candidates.Insert(post);
				}

				if (candidates.IsEmpty())
					continue;

				chosen.Insert(candidates.GetRandomElement());
				added = true;
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsClear(EEF_GarrisonPost post, array<EEF_GarrisonPost> chosen)
	{
		foreach (EEF_GarrisonPost other : chosen)
		{
			if (other == post || vector.Distance(other.m_vFloor, post.m_vFloor) < m_fSpacing)
				return false;
		}

		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! One soldier on a post, facing the way the post looks, alone in a new group with a Defend waypoint
	protected void SpawnGuard(EEF_GarrisonPost post, ResourceName characterPrefab)
	{
		Resource characterResource = Resource.Load(characterPrefab);
		Resource groupResource = Resource.Load(GROUP_PREFAB);
		Resource waypointResource = Resource.Load(m_sWaypointPrefab);
		if (!characterResource.IsValid() || !groupResource.IsValid() || !waypointResource.IsValid())
		{
			Print(string.Format("[EEF Garrison] ERROR: Could not load %1, the group or the waypoint prefab.", characterPrefab), LogLevel.ERROR);
			return;
		}

		BaseWorld world = GetOwner().GetWorld();
		EntitySpawnParams params = new EntitySpawnParams();
		params.TransformMode = ETransformMode.WORLD;
		Math3D.DirectionAndUpMatrix(post.m_vFace, vector.Up, params.Transform);
		params.Transform[3] = post.m_vFloor + Vector(0, 0.05, 0);

		IEntity character = GetGame().SpawnEntityPrefab(characterResource, world, params);
		if (!character)
		{
			Print(string.Format("[EEF Garrison] ERROR: Failed to spawn %1.", characterPrefab), LogLevel.ERROR);
			return;
		}

		SCR_AIGroup.IgnoreSpawning(true);
		SCR_AIGroup group = SCR_AIGroup.Cast(GetGame().SpawnEntityPrefab(groupResource, world, params));
		SCR_AIGroup.IgnoreSpawning(false);

		FactionAffiliationComponent affiliation = FactionAffiliationComponent.Cast(character.FindComponent(FactionAffiliationComponent));
		if (group && affiliation)
			group.SetFaction(affiliation.GetAffiliatedFaction());

		if (!group || !group.AddAIEntityToGroup(character))
		{
			Print(string.Format("[EEF Garrison] ERROR: Could not put %1 in a group (is it a character prefab?).", characterPrefab), LogLevel.ERROR);
			SCR_EntityHelper.DeleteEntityAndChildren(character);
			if (group)
				SCR_EntityHelper.DeleteEntityAndChildren(group);

			return;
		}

		AIWaypoint waypoint = AIWaypoint.Cast(GetGame().SpawnEntityPrefab(waypointResource, world, params));
		if (waypoint)
		{
			waypoint.SetCompletionRadius(m_fHoldRadius);
			group.AddWaypoint(waypoint);
		}

		if (m_bKeepActive)
			KeepActive(character);

		bool pinned;
		if (IsPinnedKind(post.m_eType))
		{
			pinned = Pin(character);
			if (!pinned)
				Print(string.Format("[EEF Garrison] ERROR: Could not pin the soldier at %1.", post.m_vFloor), LogLevel.ERROR);
		}

		EEF_GarrisonGuard guard = new EEF_GarrisonGuard();
		guard.m_Character = character;
		guard.m_Group = group;
		guard.m_Waypoint = waypoint;
		guard.m_vPost = post.m_vFloor;
		guard.m_eType = post.m_eType;
		guard.m_bPinned = pinned;
		m_aGuards.Insert(guard);

		if (m_bDebug)
			Print(string.Format("[EEF Garrison] Soldier %1 on a %2 post at %3%4", m_aGuards.Count(), typename.EnumToString(EEF_EGarrisonPostType, post.m_eType), post.m_vFloor, PinnedText(pinned)), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsPinnedKind(EEF_EGarrisonPostType type)
	{
		switch (type)
		{
			case EEF_EGarrisonPostType.SENTRY: return m_bPinSentry;
			case EEF_EGarrisonPostType.GATE: return m_bPinEntry;
			case EEF_EGarrisonPostType.ENTRY: return m_bPinDoor;
			case EEF_EGarrisonPostType.WINDOW_GOOD: return m_bPinWindow;
			case EEF_EGarrisonPostType.WINDOW_WEAK: return m_bPinWindow;
			case EEF_EGarrisonPostType.ROOF: return m_bPinRoof;
			case EEF_EGarrisonPostType.DOOR: return m_bPinInsideDoor;
		}

		return false;
	}

	//------------------------------------------------------------------------------------------------
	//! Limits the soldier to standing still for every action up to and including combat. Actions with a
	//! higher cause (getting away from a grenade or vehicle, tending a wound) can still move him.
	protected bool Pin(IEntity character)
	{
		AIControlComponent control = AIControlComponent.Cast(character.FindComponent(AIControlComponent));
		if (!control)
			return false;

		AIAgent agent = control.GetControlAIAgent();
		if (!agent)
			return false;

		SCR_AICharacterSettingsComponent settings = SCR_AICharacterSettingsComponent.Cast(agent.FindComponent(SCR_AICharacterSettingsComponent));
		if (!settings)
			return false;

		SCR_AICharacterMovementSpeedSetting still = SCR_AICharacterMovementSpeedSetting.Create(SCR_EAISettingOrigin.SCENARIO, SCR_EAIBehaviorCause.COMBAT, EMovementType.IDLE);
		return settings.AddCharacterSetting(still, false);
	}

	//------------------------------------------------------------------------------------------------
	protected string PinnedText(bool pinned)
	{
		if (pinned)
			return ", pinned";

		return string.Empty;
	}

	//------------------------------------------------------------------------------------------------
	//! AI far from every player is otherwise switched off
	protected void KeepActive(IEntity character)
	{
		AIControlComponent control = AIControlComponent.Cast(character.FindComponent(AIControlComponent));
		if (!control)
			return;

		AIAgent agent = control.GetControlAIAgent();
		if (agent)
			agent.SetPermanentLOD(0);
	}

	//------------------------------------------------------------------------------------------------
	//! How well everyone is holding: distance from post, and height lost or gained
	protected void DebugReport()
	{
		int alive, onPost, pinnedAlive, pinnedOnPost;
		foreach (int index, EEF_GarrisonGuard guard : m_aGuards)
		{
			if (!guard.m_Character)
				continue;

			SCR_CharacterDamageManagerComponent damage = SCR_CharacterDamageManagerComponent.Cast(guard.m_Character.FindComponent(SCR_CharacterDamageManagerComponent));
			if (damage && damage.GetState() == EDamageState.DESTROYED)
				continue;

			alive++;
			if (guard.m_bPinned)
				pinnedAlive++;

			vector position = guard.m_Character.GetOrigin();
			float distance = vector.Distance(position, guard.m_vPost);
			if (distance <= 1.5)
			{
				onPost++;
				if (guard.m_bPinned)
					pinnedOnPost++;
			}
			else
			{
				Print(string.Format("[EEF Garrison] Soldier %1 (%2 post%5) is %3 m away, height change %4", index + 1, typename.EnumToString(EEF_EGarrisonPostType, guard.m_eType), distance, position[1] - guard.m_vPost[1], PinnedText(guard.m_bPinned)), LogLevel.NORMAL);
			}
		}

		Print(string.Format("[EEF Garrison] %1: %2 alive of %3, %4 within 1.5 m of post. Pinned: %5 of %6 on post", GetOwner().GetName(), alive, m_aGuards.Count(), onPost, pinnedOnPost, pinnedAlive), LogLevel.NORMAL);
		ReportPatrols();
		foreach (EEF_GarrisonIndoorPatrol indoor : m_aIndoor)
			indoor.Report();
	}
}
