// ============================================================
// EEF_GarrisonScanner.c
// Enfusion Extended Framework - Garrison: finding positions
//
// Reads the windows, doors, roofs, walls and built-in sentry posts within a
// radius and works out where soldiers could stand. Used by
// EEF_GarrisonComponent in a running mission and by the editor preview
// entity (EEF_GarrisonProbeEntity.c), so both see the same positions.
// ============================================================

enum EEF_EGarrisonPostType
{
	WINDOW_GOOD,
	WINDOW_WEAK,
	ENTRY,
	GATE,
	DOOR,
	ROOF,
	SENTRY,
	REJECTED
}

enum EEF_EGarrisonGuardSide
{
	BOTH,
	INSIDE,
	OUTSIDE
}

//! A doorway in a building: one door, or the two leaves of a double door
class EEF_GarrisonDoorway
{
	vector m_vStart;	//! One side of the doorway, at floor level
	vector m_vEnd;		//! The other side
	vector m_vNormal;	//! Horizontal direction through it
	IEntity m_Building;
	string m_sName;
	bool m_bNamedOutside;
	bool m_bNamedInside;
	ref array<IEntity> m_aParts = {};	//! Door and frame, ignored by traces
}

class EEF_GarrisonPost
{
	EEF_EGarrisonPostType m_eType;
	vector m_vFloor;	//! Where the soldier's feet would be
	vector m_vFace;		//! Horizontal direction the soldier would look
}

//! A wall or fence piece reduced to a line along the ground
class EEF_GarrisonWall
{
	IEntity m_Entity;
	vector m_vStart;
	vector m_vEnd;
	float m_fThickness;
}

//! A break in the walls, or a gate
class EEF_GarrisonOpening
{
	vector m_vStart;
	vector m_vEnd;
	bool m_bGate;
	bool m_bGateOnly;	//! Made from gate doors, not found as a way out of the floor plan
	int m_iCompound = -1;	//! Which compound it leads into, or -1
	string m_sLabel;
	vector m_vInsideTowards;	//! A point on the compound side of the opening
}

//! An area closed in by walls, fences and buildings
class EEF_GarrisonCompound
{
	vector m_vCentre;
	vector m_vAnchor;	//! The roomiest spot inside, always within the compound
	float m_fArea;		//! Square metres
	ref array<vector> m_aMarks = {};			//! Ground points spread over it, for drawing
	ref array<vector> m_aPatrolPoints = {};	//! Open ground inside, spaced apart
	ref array<vector> m_aPerimeter = {};		//! A loop just inside the outer wall, in order round the compound
	float m_fRoom;			//! Radius of the widest clear circle inside, in metres
	int m_iOpenPercent;		//! Share of its edge that is open ground rather than wall or building
	int m_iWallPercent;		//! Share of its edge that is wall, fence or gate
}

//! Standing spots inside one building, sorted into floors
class EEF_GarrisonInterior
{
	IEntity m_Building;
	string m_sName;
	ref array<float> m_aFloorHeights = {};	//! Lowest first
	ref array<vector> m_aPoints = {};
	ref array<int> m_aFloors = {};			//! Floor of each point, counting from 0
}

class EEF_GarrisonScanner
{
	// Settings: set before Scan()
	float m_fRadius = 30;
	float m_fWindowSetback = 1;
	float m_fGoodView = 25;
	float m_fMaxOpening = 12;
	EEF_EGarrisonGuardSide m_eGuardSide;
	bool m_bInteriorDoors = true;
	bool m_bRoofsWithoutAccess;
	float m_fMinCompoundArea = 400;	//! Square metres
	bool m_bCompoundsOnly;				//! Keep only posts inside a compound
	bool m_bVerbose;	//! Log everything the scan finds

	protected BaseWorld m_World;
	protected vector m_vCentre;

	protected ref array<ref EEF_GarrisonDoorway> m_aDoorways = {};
	protected static const float ROOF_SPACING = 0.5;
	protected static const float ROOF_MIN_HEIGHT = 2.5;	//! Lower flat surfaces are not roofs
	protected static const int ROOF_MIN_CELLS = 24;		//! 6 square metres
	protected ref array<IEntity> m_aLadders = {};
	protected ref array<IEntity> m_aSmartOwners = {};		//! Entities carrying the game's sentry posts
	protected ref map<string, int> m_mStructures = new map<string, int>();
	protected int m_iFiringWindows;
	protected ref map<string, int> m_mObjectsUnderfoot = new map<string, int>();
	protected int m_iRoofsUsed;
	protected int m_iRoofsNoAccess;
	static const float EYE_HEIGHT = 1.5;
	protected static const float EDGE_REACH = 0.6;		//! How far round a post's feet is checked for drops
	protected static const float MAX_STEP_DOWN = 0.4;	//! A fall further than this beside a post rules it out
	protected ref map<string, int> m_mPassedOver = new map<string, int>();	//! Why door and entry positions were skipped
	protected static const float MIN_OPENING = 1.2;
	protected ref array<IEntity> m_aBarriers = {};
	protected ref array<IEntity> m_aGateDoors = {};
	protected ref array<IEntity> m_aGateParts = {};
	ref array<ref EEF_GarrisonWall> m_aWalls = {};
	ref array<ref EEF_GarrisonOpening> m_aOpenings = {};
	ref array<ref EEF_GarrisonCompound> m_aCompounds = {};
	protected string m_sTimings;
	protected int m_iLap;

	protected ref array<bool> m_aEdge = {};	//! Cells at the rim of the scan
	protected ref array<int> m_aWallId = {};	//! Which wall piece or gate fills a cell, or -1
	protected ref array<int> m_aLabels = {};	//! Which patch of open ground a cell belongs to
	protected ref map<int, int> m_mCompoundOfLabel = new map<int, int>();
	protected ref array<int> m_aOwner = {};	//! Compound a cell, or the building on it, belongs to, or -1
	protected static const int OUTSIDE = 1;			//! Label of the ground reachable from the rim
	protected static const float OWN_WALL_LIMIT = 0.6;	//! More of an area's wall than this already belonging to others rules it out

	protected static const float PATROL_CLEARANCE = 1.5;
	protected static const float PATROL_SPACING = 8;
	protected static const int PATROL_MAX_POINTS = 24;
	protected static const float PERIMETER_INSET = 1.5;		//! Corners are set this far from anything solid where there is room
	protected static const float PERIMETER_NARROW = 0.9;	//! Least clearance a route may use, so strips behind buildings count
	protected static const float PERIMETER_TOLERANCE = 2;	//! The edge may stray this far from a leg before it counts as a corner
	protected static const float PERIMETER_SHORTEST_LEG = 5;
	// Floor plan of the area round the probe
	protected static const float MIN_HALF_WIDTH = 0.5;	//! Narrower than twice this cannot be walked through
	protected ref array<bool> m_aBlocked = {};
	protected ref array<float> m_aClearance = {};
	protected float m_fCell;
	protected int m_iSide;
	protected vector m_vGridMin;
	protected static const float VIEW_RANGE = 100;
	protected static const float OUTSIDE_VIEW = 12;	//! A roofed side with this much view counts as outside (balcony, overhang)
	ref array<ref EEF_GarrisonPost> m_aSpots = {};
	protected ref array<IEntity> m_aRoots = {};
	protected ref map<string, int> m_mRejects = new map<string, int>();
	string m_sSummary;

	//------------------------------------------------------------------------------------------------
	//! Notes how long the stage just finished took
	protected void Lap(string stage)
	{
		int now = System.GetTickCount();
		m_sTimings += string.Format("%1: %2, ", stage, now - m_iLap);
		m_iLap = now;
	}

	//------------------------------------------------------------------------------------------------
	protected vector GetOrigin()
	{
		return m_vCentre;
	}

	//------------------------------------------------------------------------------------------------
	protected BaseWorld GetWorld()
	{
		return m_World;
	}

	//------------------------------------------------------------------------------------------------
	protected void Log(string message, LogLevel level = LogLevel.NORMAL)
	{
		if (m_bVerbose)
			Print(message, level);
	}

	//------------------------------------------------------------------------------------------------
	// SCAN
	//------------------------------------------------------------------------------------------------
	void Scan(BaseWorld world, vector centre)
	{
		m_World = world;
		m_vCentre = centre;
		int started = System.GetTickCount();
		m_iLap = started;
		m_sTimings = string.Empty;
		m_aSpots.Clear();
		m_aRoots.Clear();
		m_mRejects.Clear();
		m_aBarriers.Clear();
		m_aGateDoors.Clear();
		m_aGateParts.Clear();
		m_aDoorways.Clear();
		m_mPassedOver.Clear();
		m_aLadders.Clear();
		m_mObjectsUnderfoot.Clear();
		m_aSmartOwners.Clear();
		m_mStructures.Clear();
		m_iFiringWindows = 0;

		GetWorld().QueryEntitiesBySphere(GetOrigin(), m_fRadius, CollectRoot);

		int buildings, windows, doors, ladders;
		array<IEntity> parts = {};
		foreach (IEntity structure : m_aRoots)
		{
			parts.Clear();
			CollectDescendants(structure, parts);
			foreach (IEntity child : parts)
				AddSmartOwner(child);

			if (!Building.Cast(structure) || IsBarrier(structure))
				continue;

			string structureName = FilePath.StripPath(SCR_ResourceNameUtils.GetPrefabName(structure));
			int seen;
			m_mStructures.Find(structureName, seen);
			m_mStructures.Set(structureName, seen + 1);
		}

		EvaluateSmartPosts();
		Lap("find structures");

		foreach (IEntity root : m_aRoots)
		{
			if (Building.Cast(root))
				buildings++;

			parts.Clear();
			parts.Insert(root);
			CollectDescendants(root, parts);

			foreach (IEntity part : parts)
			{
				// Large buildings reach beyond the radius: only use the parts inside it
				if (vector.DistanceXZ(part.GetOrigin(), GetOrigin()) > m_fRadius)
					continue;

				if (DoorComponent.Cast(part.FindComponent(DoorComponent)))
				{
					doors++;
					// Gates are handled with the compound entries; other doors as building doorways
					if (!IsGate(part))
					{
						AddDoorLeaf(part, root);
					}
					else if (!m_aGateDoors.Contains(part))
					{
						m_aGateDoors.Insert(part);
						m_aGateParts.Insert(part);
						CollectDescendants(part, m_aGateParts);
					}

					continue;
				}

				if (IsWindow(part) && !IsWindow(part.GetParent()))
				{
					windows++;
					EvaluateWindow(part);
					continue;
				}

				string partName = SCR_ResourceNameUtils.GetPrefabName(part);
				if (partName.Contains("/Ladders/"))
				{
					ladders++;
					m_aLadders.Insert(part);
				}
			}
		}

		Lap("windows");
		EvaluateDoorways();
		Lap("doors");
		EvaluateRoofs();
		Lap("roofs");
		BuildWalls();
		Lap("walls");
		FindOpenings();
		ClassifyEntries();
		if (m_bCompoundsOnly)
			KeepCompoundPosts();

		Lap("entry posts");

		Report(buildings, windows, doors, ladders, System.GetTickCount() - started);
		ReportEntries();
		Log("[GarrisonScan] Time in ms - " + m_sTimings, LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	protected bool CollectRoot(IEntity entity)
	{
		if (IsBarrier(entity))
			m_aBarriers.Insert(entity);

		AddSmartOwner(entity);

		IEntity root = entity;
		while (root.GetParent())
			root = root.GetParent();

		if (!Building.Cast(root) && !DoorComponent.Cast(entity.FindComponent(DoorComponent)))
			return true;

		if (!m_aRoots.Contains(root))
			m_aRoots.Insert(root);

		return true;
	}

	//------------------------------------------------------------------------------------------------
	protected void CollectDescendants(IEntity entity, array<IEntity> outParts)
	{
		IEntity child = entity.GetChildren();
		while (child)
		{
			outParts.Insert(child);
			CollectDescendants(child, outParts);
			child = child.GetSibling();
		}
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsWindow(IEntity entity)
	{
		if (!entity)
			return false;

		string prefabName = SCR_ResourceNameUtils.GetPrefabName(entity);
		return prefabName.Contains("/Windows/") && !prefabName.Contains("GlassBlock");
	}

	//------------------------------------------------------------------------------------------------
	//! World centre of a flat part (window, door) and the horizontal direction through it.
	//! The thinner horizontal side of its bounds is taken as the way through.
	protected bool GetOpening(IEntity part, out vector centre, out vector normal)
	{
		vector mins, maxs;
		part.GetBounds(mins, maxs);
		vector size = maxs - mins;
		if (size[1] < 0.3)
			return false;

		vector axis = vector.Forward;
		if (size[0] < size[2])
			axis = vector.Right;

		vector mat[4];
		part.GetWorldTransform(mat);
		vector localCentre = (mins + maxs) * 0.5;
		centre = localCentre.Multiply4(mat);
		normal = axis.Multiply3(mat);
		normal[1] = 0;
		if (normal.Length() < 0.1)
			return false;

		normal.Normalize();
		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! \return distance travelled before hitting something, up to the full length
	protected float Trace(vector from, vector to, array<IEntity> exclude)
	{
		TraceParam param = new TraceParam();
		param.Start = from;
		param.End = to;
		param.Flags = TraceFlags.WORLD | TraceFlags.ENTS;
		param.LayerMask = EPhysicsLayerDefs.Projectile;
		param.ExcludeArray = exclude;

		float fraction = GetWorld().TraceMove(param, null);
		return fraction * vector.Distance(from, to);
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsRoofed(vector point, array<IEntity> exclude)
	{
		return Trace(point, point + Vector(0, 40, 0), exclude) < 39.9;
	}

	//------------------------------------------------------------------------------------------------
	//! Average view from an opening, across three directions spread 30 degrees apart
	protected float AverageView(vector centre, vector direction, array<IEntity> exclude)
	{
		float total;
		for (int i = -1; i <= 1; i++)
		{
			float angle = i * 30 * Math.DEG2RAD;
			vector turned = Vector(direction[0] * Math.Cos(angle) - direction[2] * Math.Sin(angle), 0, direction[0] * Math.Sin(angle) + direction[2] * Math.Cos(angle));
			vector from = centre + turned * 0.35;
			total += Trace(from, from + turned * VIEW_RANGE, exclude);
		}

		return total / 3;
	}

	//------------------------------------------------------------------------------------------------
	//! Floor under a point beside an opening, room for a soldier to stand there, and nowhere to fall.
	//! \return empty string when fine, otherwise the reason it fails
	protected string CheckStanding(vector besideOpening, array<IEntity> exclude, out vector floor)
	{
		TraceParam down = new TraceParam();
		down.Start = besideOpening;
		down.End = besideOpening - Vector(0, 3.5, 0);
		down.Flags = TraceFlags.WORLD | TraceFlags.ENTS;
		down.LayerMask = EPhysicsLayerDefs.Projectile;
		down.ExcludeArray = exclude;

		float drop = GetWorld().TraceMove(down, null) * 3.5;
		if (drop > 3.4)
			return "no floor";

		floor = besideOpening - Vector(0, drop, 0);

		if (IsLooseObject(down.TraceEnt))
			return "on top of an object";

		TraceSphere body = new TraceSphere();
		body.Radius = 0.25;
		body.Start = floor + Vector(0, 1.75, 0);
		body.End = floor + Vector(0, 0.4, 0);
		body.Flags = TraceFlags.WORLD | TraceFlags.ENTS;
		body.LayerMask = EPhysicsLayerDefs.Projectile;
		body.ExcludeArray = exclude;
		if (GetWorld().TraceMove(body, null) < 0.95)
			return "no standing room";

		return CheckEdges(floor, exclude);
	}

	//------------------------------------------------------------------------------------------------
	//! Crates, furniture, wall tops and the like are not floor
	protected bool IsLooseObject(IEntity entity)
	{
		if (!entity)
			return false;

		string prefabName = SCR_ResourceNameUtils.GetPrefabName(entity);
		if (prefabName.IsEmpty() && entity.GetParent())
			prefabName = SCR_ResourceNameUtils.GetPrefabName(entity.GetParent());

		bool loose = prefabName.Contains("/Props/") || prefabName.Contains("/Furniture/") || prefabName.Contains("/Vehicles/") || prefabName.Contains("/Vegetation/") || prefabName.Contains("/Walls/") || prefabName.Contains("Railing");
		if (loose)
		{
			string fileName = FilePath.StripPath(prefabName);
			int times;
			m_mObjectsUnderfoot.Find(fileName, times);
			m_mObjectsUnderfoot.Set(fileName, times + 1);
		}

		return loose;
	}

	//------------------------------------------------------------------------------------------------
	//! Looks all round the feet: each way there must be something solid at knee height, or floor
	//! close to the same level. Rules out ledges, railing tops and unprotected edges.
	protected string CheckEdges(vector floor, array<IEntity> exclude)
	{
		vector knee = floor + Vector(0, 0.5, 0);
		for (int i = 0; i < 8; i++)
		{
			float angle = i * Math.PI2 / 8;
			vector beside = knee + Vector(Math.Cos(angle), 0, Math.Sin(angle)) * EDGE_REACH;
			if (Trace(knee, beside, exclude) < EDGE_REACH - 0.05)
				continue;

			if (Trace(beside, beside - Vector(0, 0.5 + MAX_STEP_DOWN, 0), exclude) >= 0.5 + MAX_STEP_DOWN - 0.02)
				return "ledge or drop beside post";
		}

		return string.Empty;
	}

	//------------------------------------------------------------------------------------------------
	protected void EvaluateWindow(IEntity window)
	{
		vector centre, normal;
		if (!GetOpening(window, centre, normal))
		{
			Reject("no usable shape", window.GetOrigin());
			return;
		}

		array<IEntity> exclude = {window};
		CollectDescendants(window, exclude);
		EvaluateWindowAt(centre, normal, exclude);
	}

	//------------------------------------------------------------------------------------------------
	protected void EvaluateWindowAt(vector centre, vector normal, array<IEntity> exclude)
	{

		vector sideA = centre + normal * m_fWindowSetback;
		vector sideB = centre - normal * m_fWindowSetback;
		bool roofA = IsRoofed(sideA, exclude);
		bool roofB = IsRoofed(sideB, exclude);

		// outward points from the inside of the building to the outside
		vector outward;
		if (roofA && !roofB)
			outward = -normal;
		else if (roofB && !roofA)
			outward = normal;
		else if (roofA && roofB)
		{
			float viewA = AverageView(centre, normal, exclude);
			float viewB = AverageView(centre, -normal, exclude);
			if (viewA >= OUTSIDE_VIEW && viewB < OUTSIDE_VIEW)
				outward = normal;
			else if (viewB >= OUTSIDE_VIEW && viewA < OUTSIDE_VIEW)
				outward = -normal;
			else
			{
				Reject("cannot tell inside from outside", centre);
				return;
			}
		}
		else
		{
			Reject("no roof either side", centre);
			return;
		}

		// Straight back from the window first, then nearer, further, and either side
		array<float> depth = {1, 0.75, 1.35, 1, 1};
		array<float> sideways = {0, 0, 0, 0.45, -0.45};
		vector across = Vector(-outward[2], 0, outward[0]);

		string firstProblem;
		for (int i = 0; i < depth.Count(); i++)
		{
			vector inside = centre - outward * (m_fWindowSetback * depth[i]) + across * sideways[i];
			vector floor;
			string problem = CheckWindowPost(inside, centre, exclude, floor);
			if (problem.IsEmpty())
			{
				EEF_EGarrisonPostType type = EEF_EGarrisonPostType.WINDOW_WEAK;
				if (AverageView(centre, outward, exclude) >= m_fGoodView)
					type = EEF_EGarrisonPostType.WINDOW_GOOD;

				AddSpot(type, floor, outward);
				return;
			}

			if (firstProblem.IsEmpty())
				firstProblem = problem;
		}

		Reject(firstProblem, centre);
	}

	//------------------------------------------------------------------------------------------------
	protected string CheckWindowPost(vector point, vector windowCentre, array<IEntity> exclude, out vector floor)
	{
		string problem = CheckStanding(point, exclude, floor);
		if (!problem.IsEmpty())
			return problem;

		float height = windowCentre[1] - floor[1];
		if (height < 0.6 || height > 2.4)
			return "window too high or low for the floor";

		vector eye = floor + Vector(0, EYE_HEIGHT, 0);
		if (Trace(eye, windowCentre, exclude) < vector.Distance(eye, windowCentre) - 0.15)
			return "blocked between post and window";

		return string.Empty;
	}

	//------------------------------------------------------------------------------------------------
	protected void AddDoorLeaf(IEntity door, IEntity building)
	{
		vector centre, normal;
		if (!GetOpening(door, centre, normal))
			return;

		vector mins, maxs;
		door.GetBounds(mins, maxs);
		float halfWidth = Math.Max(maxs[0] - mins[0], maxs[2] - mins[2]) * 0.5;
		vector across = Vector(-normal[2], 0, normal[0]);
		vector floorCentre = centre - Vector(0, (maxs[1] - mins[1]) * 0.5, 0);

		EEF_GarrisonDoorway doorway = new EEF_GarrisonDoorway();
		doorway.m_vStart = floorCentre - across * halfWidth;
		doorway.m_vEnd = floorCentre + across * halfWidth;
		doorway.m_vNormal = normal;
		doorway.m_Building = building;
		doorway.m_aParts.Insert(door);
		CollectDescendants(door, doorway.m_aParts);

		// The door's prefabs, up to the building itself, may say whether it is an outside door
		IEntity current = door;
		while (current && current != building)
		{
			string fileName = FilePath.StripPath(SCR_ResourceNameUtils.GetPrefabName(current));
			if (doorway.m_sName.IsEmpty())
				doorway.m_sName = fileName;

			fileName.ToUpper();
			if (fileName.Contains("_EXT"))
				doorway.m_bNamedOutside = true;

			if (fileName.Contains("_INT"))
				doorway.m_bNamedInside = true;

			current = current.GetParent();
		}

		if (door.GetParent() && door.GetParent() != building)
			doorway.m_aParts.Insert(door.GetParent());

		foreach (EEF_GarrisonDoorway other : m_aDoorways)
		{
			if (other.m_Building != building || Math.AbsFloat(vector.Dot(other.m_vNormal, normal)) < 0.9 || Math.AbsFloat(other.m_vStart[1] - floorCentre[1]) > 0.5)
				continue;

			float gap = Math.Min(vector.DistanceXZ(other.m_vStart, doorway.m_vStart), vector.DistanceXZ(other.m_vStart, doorway.m_vEnd));
			gap = Math.Min(gap, Math.Min(vector.DistanceXZ(other.m_vEnd, doorway.m_vStart), vector.DistanceXZ(other.m_vEnd, doorway.m_vEnd)));
			if (gap > 0.45)
				continue;

			// Second leaf of a double door: widen the first to cover both
			WidenDoorway(other, doorway.m_vStart, doorway.m_vEnd);
			foreach (IEntity part : doorway.m_aParts)
				other.m_aParts.Insert(part);

			other.m_bNamedOutside = other.m_bNamedOutside || doorway.m_bNamedOutside;
			other.m_bNamedInside = other.m_bNamedInside || doorway.m_bNamedInside;
			return;
		}

		m_aDoorways.Insert(doorway);
	}

	//------------------------------------------------------------------------------------------------
	//! Sets a doorway to the two points furthest apart among its own sides and two more
	protected void WidenDoorway(EEF_GarrisonDoorway doorway, vector first, vector second)
	{
		vector points[4];
		points[0] = doorway.m_vStart;
		points[1] = doorway.m_vEnd;
		points[2] = first;
		points[3] = second;

		float widest;
		for (int a = 0; a < 4; a++)
		{
			for (int b = a + 1; b < 4; b++)
			{
				float width = vector.DistanceXZ(points[a], points[b]);
				if (width <= widest)
					continue;

				widest = width;
				doorway.m_vStart = points[a];
				doorway.m_vEnd = points[b];
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void EvaluateDoorways()
	{
		int outsideDoors, insideDoors;
		vector lift = Vector(0, 1.2, 0);

		foreach (EEF_GarrisonDoorway doorway : m_aDoorways)
		{
			vector normal = doorway.m_vNormal;
			vector mouth = (doorway.m_vStart + doorway.m_vEnd) * 0.5 + lift;

			// A shutter over a firing slit moves like a door but is a window
			if (IsFiringWindow(doorway))
			{
				vector centre, through;
				if (GetOpening(doorway.m_aParts[0], centre, through))
				{
					m_iFiringWindows++;
					EvaluateWindowAt(centre, through, doorway.m_aParts);
				}

				continue;
			}

			// Looked at 2.5 m out, past a porch or canopy
			bool roofA = IsRoofed(mouth + normal * 2.5, doorway.m_aParts);
			bool roofB = IsRoofed(mouth - normal * 2.5, doorway.m_aParts);

			bool isOutside = doorway.m_bNamedOutside;
			if (!doorway.m_bNamedOutside && !doorway.m_bNamedInside)
				isOutside = !roofA || !roofB;

			// Some upstairs inside doors use outside-door prefabs: well above the building's lowest
			// doorway with a roof over both sides is an inside door, whatever its name says
			float lowest = doorway.m_vStart[1];
			foreach (EEF_GarrisonDoorway sameBuilding : m_aDoorways)
			{
				if (sameBuilding.m_Building == doorway.m_Building && sameBuilding.m_vStart[1] < lowest)
					lowest = sameBuilding.m_vStart[1];
			}

			if (isOutside && roofA && roofB && doorway.m_vStart[1] - lowest > 2.5)
				isOutside = false;

			if (!isOutside)
			{
				insideDoors++;
				if (!m_bInteriorDoors)
					continue;

				// One pair, on whichever side has room, watching the door
				if (FlankDoorway(doorway, normal, mouth - normal * 2, EEF_EGarrisonPostType.DOOR) == 0)
					FlankDoorway(doorway, -normal, mouth + normal * 2, EEF_EGarrisonPostType.DOOR);

				continue;
			}

			outsideDoors++;
			vector outward = normal;
			if (roofA && !roofB)
			{
				outward = -normal;
			}
			else if (roofA == roofB)
			{
				bool nearA = IsRoofed(mouth + normal * 1.0, doorway.m_aParts);
				bool nearB = IsRoofed(mouth - normal * 1.0, doorway.m_aParts);
				if (nearA && !nearB)
				{
					outward = -normal;
				}
				else if (nearA == nearB)
				{
					// No difference in cover: outside is the side away from the middle of the building
					vector mins, maxs;
					doorway.m_Building.GetWorldBounds(mins, maxs);
					if (vector.Dot(normal, mouth - (mins + maxs) * 0.5) < 0)
						outward = -normal;
				}
			}

			int placed;
			if (m_eGuardSide != EEF_EGarrisonGuardSide.OUTSIDE)
				placed += FlankDoorway(doorway, -outward, mouth + outward * 4, EEF_EGarrisonPostType.ENTRY);

			if (m_eGuardSide != EEF_EGarrisonGuardSide.INSIDE)
				placed += FlankDoorway(doorway, outward, mouth + outward * 20, EEF_EGarrisonPostType.ENTRY);

			Log(string.Format("[GarrisonScan] Outside door %1 at %2: %3 posts", doorway.m_sName, mouth - lift, placed), LogLevel.NORMAL);
		}

		Log(string.Format("[GarrisonScan] Doorways: %1 outside, %2 inside", outsideDoors, insideDoors), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	protected int FlankDoorway(EEF_GarrisonDoorway doorway, vector side, vector watch, EEF_EGarrisonPostType type)
	{
		array<float> beside = {0.4, 0.15, 0.7};
		array<float> depth = {0.7, 0.5, 1.1};
		return FlankPosts(doorway.m_vStart, doorway.m_vEnd, side, watch, doorway.m_aParts, beside, depth, type);
	}

	//------------------------------------------------------------------------------------------------
	//! One guard beside each side of an opening, off the walking line, on the side given.
	//! \param side horizontal direction from the opening's line to the guards
	//! \param watch point the guards look towards
	//! \param beside distances past each side of the opening to try, best first
	//! \param depth distances out from the opening's line to try, best first
	//! \return how many posts were placed
	protected int FlankPosts(vector start, vector end, vector side, vector watch, array<IEntity> exclude, array<float> beside, array<float> depth, EEF_EGarrisonPostType type)
	{
		vector middle = (start + end) * 0.5;
		vector mouth = middle + side * 0.4 + Vector(0, 1.2, 0);

		vector ends[2];
		ends[0] = start;
		ends[1] = end;

		int placed;
		for (int i = 0; i < 2; i++)
		{
			vector along = ends[i] - middle;
			along[1] = 0;
			if (along.Length() < 0.1)
				continue;

			along.Normalize();
			bool done;
			foreach (float past : beside)
			{
				foreach (float out_ : depth)
				{
					vector point = ends[i] + along * past + side * out_;
					point[1] = ends[i][1] + 1.5;

					vector floor;
					string problem = CheckStanding(point, exclude, floor);
					if (!problem.IsEmpty())
					{
						int times;
						m_mPassedOver.Find(problem, times);
						m_mPassedOver.Set(problem, times + 1);
						continue;
					}

					// Same level as the opening (a step or two either way)
					if (Math.AbsFloat(floor[1] - ends[i][1]) > 1.2)
						continue;

					// Nothing between the guard and the opening he is guarding
					vector eye = floor + Vector(0, EYE_HEIGHT, 0);
					if (Trace(eye, mouth, exclude) < vector.Distance(eye, mouth) - 0.15)
						continue;

					vector face = watch - floor;
					face[1] = 0;
					face.Normalize();
					if (AddSpot(type, floor, face))
						placed++;

					done = true;
					break;
				}

				if (done)
					break;
			}
		}

		return placed;
	}

	//------------------------------------------------------------------------------------------------
	// BUILT-IN SENTRY POSTS
	//------------------------------------------------------------------------------------------------
	protected void AddSmartOwner(IEntity entity)
	{
		if (!entity.FindComponent(SCR_AISmartActionSentinelComponent))
			return;

		if (vector.DistanceXZ(entity.GetOrigin(), GetOrigin()) <= m_fRadius && !m_aSmartOwners.Contains(entity))
			m_aSmartOwners.Insert(entity);
	}

	//------------------------------------------------------------------------------------------------
	//! Guard towers, guard houses, gates and sandbags carry positions their makers chose for a sentry
	protected void EvaluateSmartPosts()
	{
#ifdef WORKBENCH
		WorldEditorAPI api;
		WorldEditor worldEditor = Workbench.GetModule(WorldEditor);
		if (worldEditor)
			api = worldEditor.GetApi();
#endif

		foreach (IEntity owner : m_aSmartOwners)
		{
			GenericEntity generic = GenericEntity.Cast(owner);
			if (!generic)
				continue;

			array<Managed> components = {};
			generic.FindComponents(SCR_AISmartActionSentinelComponent, components);

			vector mat[4];
			owner.GetWorldTransform(mat);
			string ownerName = FilePath.StripPath(SCR_ResourceNameUtils.GetPrefabName(owner));

			foreach (int index, Managed item : components)
			{
				SCR_AISmartActionSentinelComponent action = SCR_AISmartActionSentinelComponent.Cast(item);
				if (!action)
					continue;

				vector offset = action.GetActionOffset();
				vector look = action.GetLookPosition();
				string readFrom = "component";

#ifdef WORKBENCH
				// Not every component is set up in the editor: fall back to the stored values
				if (offset == vector.Zero && api && ReadStoredPost(api, owner, index, offset, look))
					readFrom = "prefab data";
#endif

				vector position = mat[3] + offset.Multiply3(mat);
				vector target = look;
				if (target == vector.Zero)
					target = vector.Forward * 10;

				vector face = mat[3] + target.Multiply3(mat) - position;
				face[1] = 0;
				if (face.Length() < 0.1)
					face = mat[2];

				face.Normalize();
				array<string> tags = {};
				action.GetTags(tags);
				string tag = "no tag";
				if (!tags.IsEmpty())
					tag = tags[0];

				// A raised post's stored height can sit above the structure (the USSR guard tower's does):
				// put it on the highest roofed floor underneath
				float stored = position[1];
				if (offset[1] > 1.5)
				{
					vector platform;
					if (FindPlatform(position, mat[3][1] + 1.5, platform))
						position = platform;
				}

				bool added = AddSpot(EEF_EGarrisonPostType.SENTRY, position, face);
				Log(string.Format("[GarrisonScan] Built-in post on %1: %2, offset %3 (%4), at %5, new %6", ownerName, tag, offset, readFrom, position, added), LogLevel.NORMAL);
				if (offset[1] > 1.5)
					Log(string.Format("[GarrisonScan] Raised post moved from height %1 to %2", stored, position[1]), LogLevel.NORMAL);
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	//! The highest floor with headroom below a point, preferring one with a roof over it. Looks at the
	//! point and half a metre round it, so a hatch in the middle of a platform is not a problem.
	//! \return false when there is no floor above the lowest height given
	protected bool FindPlatform(vector above, float lowest, out vector floor)
	{
		array<float> shiftX = {0, 0.5, -0.5, 0, 0};
		array<float> shiftZ = {0, 0, 0, 0.5, -0.5};
		array<IEntity> exclude = {};
		bool found, foundRoofed;

		for (int i = 0; i < shiftX.Count(); i++)
		{
			float height = above[1] + 0.3;
			for (int attempt = 0; attempt < 40 && height > lowest; attempt++)
			{
				vector from = Vector(above[0] + shiftX[i], height, above[2] + shiftZ[i]);
				float length = height - lowest;
				float drop = Trace(from, from - Vector(0, length, 0), exclude);
				if (drop >= length - 0.01)
					break;

				float surface = height - drop;
				height = surface - 0.25;

				// A trace that starts inside something solid has found no surface
				if (drop < 0.01)
					continue;

				vector stand = Vector(from[0], surface, from[2]);
				if (Trace(stand + Vector(0, 0.1, 0), stand + Vector(0, 1.7, 0), exclude) < 1.55)
					continue;

				bool roofed = Trace(stand + Vector(0, 1.7, 0), stand + Vector(0, 4, 0), exclude) < 2.25;
				bool better = !found || (roofed && !foundRoofed) || (roofed == foundRoofed && surface > floor[1] + 0.05);
				if (better)
				{
					floor = stand;
					found = true;
					foundRoofed = roofed;
				}

				// Nothing lower in this column can beat a roofed floor
				if (roofed)
					break;
			}
		}

		return found;
	}

#ifdef WORKBENCH
	//------------------------------------------------------------------------------------------------
	//! Reads the offset and look position of an entity's n-th sentry component from its editor data
	protected bool ReadStoredPost(WorldEditorAPI api, IEntity owner, int wanted, inout vector offset, inout vector look)
	{
		IEntitySource source = api.EntityToSource(owner);
		if (!source)
			return false;

		int found;
		for (int i = 0; i < source.GetComponentCount(); i++)
		{
			IEntityComponentSource component = source.GetComponent(i);
			if (component.GetClassName() != "SCR_AISmartActionSentinelComponent")
				continue;

			if (found != wanted)
			{
				found++;
				continue;
			}

			component.Get("m_vLookPosition", look);
			return component.Get("ActionOffset", offset);
		}

		return false;
	}
#endif

	//------------------------------------------------------------------------------------------------
	//! A door leaf that is really a shutter: named as one, or with its sill well above the floor both sides
	protected bool IsFiringWindow(EEF_GarrisonDoorway doorway)
	{
		string name = doorway.m_sName;
		name.ToUpper();
		if (name.Contains("_SPE"))
			return true;

		vector bottom = (doorway.m_vStart + doorway.m_vEnd) * 0.5 + Vector(0, 0.1, 0);
		for (int side = -1; side <= 1; side += 2)
		{
			vector beside = bottom + doorway.m_vNormal * (side * 0.5);
			float drop = Trace(beside, beside - Vector(0, 3, 0), doorway.m_aParts);
			if (drop < 0.7 || drop > 2.2)
				return false;
		}

		return true;
	}

	//------------------------------------------------------------------------------------------------
	// ROOFS
	//------------------------------------------------------------------------------------------------
	protected void EvaluateRoofs()
	{
		m_iRoofsUsed = 0;
		m_iRoofsNoAccess = 0;
		foreach (IEntity root : m_aRoots)
		{
			if (Building.Cast(root) && !IsBarrier(root) && MayReachRoof(root))
				FindRoofs(root);
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Tracing a roof is slow, so skip buildings with no ladder or raised doorway to reach one
	protected bool MayReachRoof(IEntity building)
	{
		if (m_bRoofsWithoutAccess)
			return true;

		vector mins, maxs;
		building.GetWorldBounds(mins, maxs);
		foreach (IEntity ladder : m_aLadders)
		{
			vector low, high;
			ladder.GetWorldBounds(low, high);
			vector middle = (low + high) * 0.5;
			if (middle[0] > mins[0] - 2 && middle[0] < maxs[0] + 2 && middle[2] > mins[2] - 2 && middle[2] < maxs[2] + 2)
				return true;
		}

		foreach (EEF_GarrisonDoorway doorway : m_aDoorways)
		{
			vector centre = (doorway.m_vStart + doorway.m_vEnd) * 0.5;
			if (centre[0] < mins[0] - 2 || centre[0] > maxs[0] + 2 || centre[2] < mins[2] - 2 || centre[2] > maxs[2] + 2)
				continue;

			if (centre[1] - GetWorld().GetSurfaceY(centre[0], centre[2]) > ROOF_MIN_HEIGHT - 0.7)
				return true;
		}

		return false;
	}

	//------------------------------------------------------------------------------------------------
	//! Height of a flat part of this building seen from the sky at a point, or -10000
	protected float RoofHeightAt(IEntity building, float x, float z, float top, float bottom)
	{
		TraceParam down = new TraceParam();
		down.Start = Vector(x, top, z);
		down.End = Vector(x, bottom, z);
		down.Flags = TraceFlags.WORLD | TraceFlags.ENTS;
		down.LayerMask = EPhysicsLayerDefs.Projectile;

		float fraction = GetWorld().TraceMove(down, null);
		if (fraction >= 1 || !down.TraceEnt || down.TraceNorm[1] < 0.92)
			return -10000;

		IEntity hit = down.TraceEnt;
		while (hit.GetParent() && hit != building)
			hit = hit.GetParent();

		if (hit != building)
			return -10000;

		float height = top - (top - bottom) * fraction;
		if (height - GetWorld().GetSurfaceY(x, z) < ROOF_MIN_HEIGHT)
			return -10000;

		return height;
	}

	//------------------------------------------------------------------------------------------------
	//! Splits what can be seen of a building from above into flat areas and posts sentries on them
	protected void FindRoofs(IEntity building)
	{
		vector mins, maxs;
		building.GetWorldBounds(mins, maxs);
		int columns = Math.Ceil((maxs[0] - mins[0]) / ROOF_SPACING) + 1;
		int rows = Math.Ceil((maxs[2] - mins[2]) / ROOF_SPACING) + 1;
		int total = columns * rows;
		if (total < ROOF_MIN_CELLS || total > 60000)
			return;

		array<float> heights = {};
		heights.Resize(total);
		array<bool> taken = {};
		taken.Resize(total);
		for (int i = 0; i < total; i++)
		{
			int across = i % columns;
			float x = mins[0] + across * ROOF_SPACING;
			int row = i / columns;
			float z = mins[2] + row * ROOF_SPACING;
			taken[i] = false;
			heights[i] = -10000;
			if (vector.DistanceXZ(Vector(x, 0, z), GetOrigin()) <= m_fRadius)
				heights[i] = RoofHeightAt(building, x, z, maxs[1] + 1, mins[1]);
		}

		for (int seed = 0; seed < total; seed++)
		{
			if (taken[seed] || heights[seed] < -9999)
				continue;

			array<int> area = {seed};
			taken[seed] = true;
			int head;
			while (head < area.Count())
			{
				int cell = area[head];
				head++;
				int column = cell % columns;
				int line = cell / columns;
				JoinRoofCell(column + 1, line, cell, columns, rows, heights, taken, area);
				JoinRoofCell(column - 1, line, cell, columns, rows, heights, taken, area);
				JoinRoofCell(column, line + 1, cell, columns, rows, heights, taken, area);
				JoinRoofCell(column, line - 1, cell, columns, rows, heights, taken, area);
			}

			if (area.Count() >= ROOF_MIN_CELLS)
				PostRoofSentries(building, area, columns, rows, mins, heights);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void JoinRoofCell(int column, int row, int from, int columns, int rows, array<float> heights, array<bool> taken, array<int> area)
	{
		if (column < 0 || row < 0 || column >= columns || row >= rows)
			return;

		int cell = row * columns + column;
		if (taken[cell] || heights[cell] < -9999 || Math.AbsFloat(heights[cell] - heights[from]) > 0.25)
			return;

		taken[cell] = true;
		area.Insert(cell);
	}

	//------------------------------------------------------------------------------------------------
	//! \return "ladder", "doorway" or an empty string
	protected string RoofAccess(array<vector> surface)
	{
		foreach (IEntity ladder : m_aLadders)
		{
			vector mins, maxs;
			ladder.GetWorldBounds(mins, maxs);
			vector middle = (mins + maxs) * 0.5;
			foreach (vector point : surface)
			{
				// The ladder's top is near roof height and its side near the roof
				if (maxs[1] > point[1] - 0.6 && maxs[1] < point[1] + 2 && vector.DistanceXZ(middle, point) < 1.6)
					return "ladder";
			}
		}

		foreach (EEF_GarrisonDoorway doorway : m_aDoorways)
		{
			vector centre = (doorway.m_vStart + doorway.m_vEnd) * 0.5;
			foreach (vector spot : surface)
			{
				if (Math.AbsFloat(centre[1] - spot[1]) < 0.7 && vector.DistanceXZ(centre, spot) < 2)
					return "doorway";
			}
		}

		return string.Empty;
	}

	//------------------------------------------------------------------------------------------------
	//! Sentries near the corners of a roof area, then midway along long edges, all looking out
	protected void PostRoofSentries(IEntity building, array<int> area, int columns, int rows, vector mins, array<float> heights)
	{
		array<vector> surface = {};
		set<int> members = new set<int>();
		vector centre;
		foreach (int cell : area)
		{
			int row = cell / columns;
			int across = cell % columns;
			vector point = Vector(mins[0] + across * ROOF_SPACING, heights[cell], mins[2] + row * ROOF_SPACING);
			surface.Insert(point);
			members.Insert(cell);
			centre += point;
		}

		centre = centre * (1.0 / surface.Count());

		string access = RoofAccess(surface);
		if (access.IsEmpty())
		{
			m_iRoofsNoAccess++;
			if (!m_bRoofsWithoutAccess)
				return;

			access = "no access found";
		}

		// Only cells a full metre in from the edge of the area can hold a sentry
		array<vector> inner = {};
		foreach (int index, int member : area)
		{
			int column = member % columns;
			int line = member / columns;
			bool surrounded = column >= 2 && column < columns - 2 && line >= 2 && line < rows - 2;
			for (int dz = -2; dz <= 2 && surrounded; dz++)
			{
				for (int dx = -2; dx <= 2; dx++)
				{
					if (dx * dx + dz * dz <= 4 && !members.Contains((line + dz) * columns + column + dx))
					{
						surrounded = false;
						break;
					}
				}
			}

			if (surrounded)
				inner.Insert(surface[index]);
		}

		vector mat[4];
		building.GetWorldTransform(mat);
		vector right = mat[0];
		vector forward = mat[2];
		right[1] = 0;
		forward[1] = 0;
		right.Normalize();
		forward.Normalize();

		// Corners first, then the middle of each side, in the building's own directions
		array<float> alongRight = {1, 1, -1, -1, 1, -1, 0, 0};
		array<float> alongForward = {1, -1, 1, -1, 0, 0, 1, -1};

		array<vector> posted = {};
		for (int d = 0; d < 8; d++)
		{
			vector outward = right * alongRight[d] + forward * alongForward[d];
			outward.Normalize();
			vector sideways = Vector(-outward[2], 0, outward[0]);
			bool corner = d < 4;

			array<int> failed = {};
			for (int attempt = 0; attempt < 6; attempt++)
			{
				int best = -1;
				float bestScore = -float.MAX;
				foreach (int candidate, vector option : inner)
				{
					if (failed.Contains(candidate))
						continue;

					vector offset = option - centre;
					float score;
					if (corner)
						score = vector.Dot(offset, right) * alongRight[d] + vector.Dot(offset, forward) * alongForward[d];
					else
						score = vector.Dot(offset, outward) - Math.AbsFloat(vector.Dot(offset, sideways)) * 0.5;

					if (score > bestScore)
					{
						bestScore = score;
						best = candidate;
					}
				}

				if (best < 0)
					break;

				// Keep sentries spread out; mid-side ones need more room
				float spacing = 3;
				if (!corner)
					spacing = 5;

				bool crowded = false;
				foreach (vector other : posted)
				{
					if (vector.DistanceXZ(other, inner[best]) < spacing)
						crowded = true;
				}

				if (crowded)
					break;

				array<IEntity> exclude = {};
				vector floor;
				if (!CheckStanding(inner[best] + Vector(0, 1, 0), exclude, floor).IsEmpty())
				{
					failed.Insert(best);
					continue;
				}

				if (AddSpot(EEF_EGarrisonPostType.ROOF, floor, outward))
					posted.Insert(floor);

				break;
			}
		}

		if (!posted.IsEmpty())
			m_iRoofsUsed++;

		Log(string.Format("[GarrisonScan] Roof of %1 at height %2: %3 square metres, %4, %5 sentries", FilePath.StripPath(SCR_ResourceNameUtils.GetPrefabName(building)), centre[1], area.Count() * ROOF_SPACING * ROOF_SPACING, access, posted.Count()), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	//! Adds a post unless one of the same kind is already almost on top of it (double doors, split windows)
	protected bool AddSpot(EEF_EGarrisonPostType type, vector floor, vector face)
	{
		foreach (EEF_GarrisonPost other : m_aSpots)
		{
			if (type != EEF_EGarrisonPostType.SENTRY && other.m_eType == EEF_EGarrisonPostType.SENTRY && vector.DistanceXZ(other.m_vFloor, floor) < 1.5 && Math.AbsFloat(other.m_vFloor[1] - floor[1]) < 1)
				return false;

			if (other.m_eType == EEF_EGarrisonPostType.REJECTED || IsWindowPost(other.m_eType) != IsWindowPost(type))
				continue;

			if (vector.DistanceXZ(other.m_vFloor, floor) < 1.2 && Math.AbsFloat(other.m_vFloor[1] - floor[1]) < 1 && vector.Dot(other.m_vFace, face) > 0.7)
				return false;
		}

		EEF_GarrisonPost spot = new EEF_GarrisonPost();
		spot.m_eType = type;
		spot.m_vFloor = floor;
		spot.m_vFace = face;
		m_aSpots.Insert(spot);
		return true;
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsWindowPost(EEF_EGarrisonPostType type)
	{
		return type == EEF_EGarrisonPostType.WINDOW_GOOD || type == EEF_EGarrisonPostType.WINDOW_WEAK;
	}

	//------------------------------------------------------------------------------------------------
	protected void Reject(string reason, vector position)
	{
		int count;
		m_mRejects.Find(reason, count);
		m_mRejects.Set(reason, count + 1);

		EEF_GarrisonPost spot = new EEF_GarrisonPost();
		spot.m_eType = EEF_EGarrisonPostType.REJECTED;
		spot.m_vFloor = position;
		m_aSpots.Insert(spot);
	}

	//------------------------------------------------------------------------------------------------
	// BUILDING INTERIORS
	//------------------------------------------------------------------------------------------------
	//! After a scan: the window and inside-door posts under a roof, grouped by building and floor
	void FindInteriors(notnull array<ref EEF_GarrisonInterior> outInteriors)
	{
		outInteriors.Clear();
		array<IEntity> nothing = {};
		foreach (EEF_GarrisonPost spot : m_aSpots)
		{
			if (!IsWindowPost(spot.m_eType) && spot.m_eType != EEF_EGarrisonPostType.DOOR)
				continue;

			IEntity building = BuildingUnder(spot.m_vFloor);
			if (!building || !IsRoofed(spot.m_vFloor + Vector(0, 1.9, 0), nothing))
				continue;

			EEF_GarrisonInterior interior = null;
			foreach (EEF_GarrisonInterior known : outInteriors)
			{
				if (known.m_Building == building)
					interior = known;
			}

			if (!interior)
			{
				interior = new EEF_GarrisonInterior();
				interior.m_Building = building;
				interior.m_sName = FilePath.StripPath(SCR_ResourceNameUtils.GetPrefabName(building));
				outInteriors.Insert(interior);
			}

			interior.m_aPoints.Insert(spot.m_vFloor);
		}

		foreach (EEF_GarrisonInterior found : outInteriors)
		{
			// A new floor starts 1.6 m above the lowest spot of the floor below
			array<float> heights = {};
			foreach (vector point : found.m_aPoints)
				heights.Insert(point[1]);

			heights.Sort();
			foreach (float height : heights)
			{
				int floors = found.m_aFloorHeights.Count();
				if (floors == 0 || height - found.m_aFloorHeights[floors - 1] > 1.6)
					found.m_aFloorHeights.Insert(height);
			}

			foreach (vector placed : found.m_aPoints)
			{
				int level;
				level = 0;
				foreach (int number, float floorHeight : found.m_aFloorHeights)
				{
					if (placed[1] >= floorHeight - 0.01)
						level = number;
				}

				found.m_aFloors.Insert(level);
			}

			Log(string.Format("[GarrisonScan] Inside %1: %2 floors, %3 spots", found.m_sName, found.m_aFloorHeights.Count(), found.m_aPoints.Count()), LogLevel.NORMAL);
		}
	}

	//------------------------------------------------------------------------------------------------
	//! The building whose floor is under a position, or null
	protected IEntity BuildingUnder(vector floor)
	{
		TraceParam down = new TraceParam();
		down.Start = floor + Vector(0, 0.5, 0);
		down.End = floor - Vector(0, 0.5, 0);
		down.Flags = TraceFlags.WORLD | TraceFlags.ENTS;
		down.LayerMask = EPhysicsLayerDefs.Projectile;
		GetWorld().TraceMove(down, null);

		IEntity root = down.TraceEnt;
		if (!root)
			return null;

		while (root.GetParent())
			root = root.GetParent();

		if (!Building.Cast(root) || IsBarrier(root))
			return null;

		return root;
	}

	//------------------------------------------------------------------------------------------------
	// WALLS AND OPENINGS
	//------------------------------------------------------------------------------------------------
	protected bool IsBarrier(IEntity entity)
	{
		if (!entity)
			return false;

		string prefabName = SCR_ResourceNameUtils.GetPrefabName(entity);
		if (prefabName.Contains("/Agriculture/Gates/"))
			return true;

		return prefabName.Contains("/Walls/") && !prefabName.Contains("Crashbarrier") && !prefabName.Contains("/BuildingParts/");
	}

	//------------------------------------------------------------------------------------------------
	//! A door that belongs to a gate, judged from its own or a parent's prefab name
	protected bool IsGate(IEntity door)
	{
		IEntity current = door;
		while (current)
		{
			string prefabName = SCR_ResourceNameUtils.GetPrefabName(current);
			prefabName.ToLower();
			if (prefabName.Contains("gate"))
				return true;

			current = current.GetParent();
			// A building's own name (a gatehouse, say) does not make its doors gates
			if (current && !current.GetParent() && Building.Cast(current) && !IsBarrier(current))
				break;
		}

		return false;
	}

	//------------------------------------------------------------------------------------------------
	protected void BuildWalls()
	{
		m_aWalls.Clear();
		foreach (IEntity piece : m_aBarriers)
		{
			if (IsBarrier(piece.GetParent()) || DoorComponent.Cast(piece.FindComponent(DoorComponent)))
				continue;

			vector mins, maxs;
			piece.GetBounds(mins, maxs);
			vector size = maxs - mins;
			if (size[1] < 0.5)
				continue;

			vector axis = vector.Right;
			float length = size[0];
			float thickness = size[2];
			if (size[2] > size[0])
			{
				axis = vector.Forward;
				length = size[2];
				thickness = size[0];
			}

			vector mat[4];
			piece.GetWorldTransform(mat);
			vector localCentre = (mins + maxs) * 0.5;
			localCentre[1] = mins[1];
			vector centre = localCentre.Multiply4(mat);
			vector direction = axis.Multiply3(mat);
			direction[1] = 0;
			if (direction.Length() < 0.1)
				continue;

			direction.Normalize();

			EEF_GarrisonWall wall = new EEF_GarrisonWall();
			wall.m_Entity = piece;
			wall.m_vStart = centre - direction * (length * 0.5);
			wall.m_vEnd = centre + direction * (length * 0.5);
			wall.m_fThickness = thickness;
			m_aWalls.Insert(wall);
		}
	}

	//------------------------------------------------------------------------------------------------
	// FLOOR PLAN: the area as a grid, used to find every way out of it
	//------------------------------------------------------------------------------------------------
	protected vector CellPosition(int cell)
	{
		int column = cell % m_iSide;
		int row = cell / m_iSide;
		return Vector(m_vGridMin[0] + (column + 0.5) * m_fCell, GetOrigin()[1], m_vGridMin[2] + (row + 0.5) * m_fCell);
	}

	//------------------------------------------------------------------------------------------------
	//! \return cell index, or -1 outside the grid
	protected int CellAt(vector position)
	{
		int column = Math.Floor((position[0] - m_vGridMin[0]) / m_fCell);
		int row = Math.Floor((position[2] - m_vGridMin[2]) / m_fCell);
		if (column < 0 || row < 0 || column >= m_iSide || row >= m_iSide)
			return -1;

		return row * m_iSide + column;
	}

	//------------------------------------------------------------------------------------------------
	protected void MarkWall(vector start, vector end, float halfWidth, int id)
	{
		int steps = Math.Ceil(vector.DistanceXZ(start, end) / (m_fCell * 0.5)) + 1;
		int reach = Math.Ceil(halfWidth / m_fCell);
		for (int i = 0; i <= steps; i++)
		{
			float along = i;
			along /= steps;
			vector centre = start + (end - start) * along;

			for (int dz = -reach; dz <= reach; dz++)
			{
				for (int dx = -reach; dx <= reach; dx++)
				{
					int cell = CellAt(centre + Vector(dx * m_fCell, 0, dz * m_fCell));
					if (cell >= 0 && vector.DistanceXZ(CellPosition(cell), centre) <= halfWidth)
					{
						m_aBlocked[cell] = true;
						m_aWallId[cell] = id;
					}
				}
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Fills the footprint of a building (its bounding box, so L-shaped buildings block more than they cover)
	protected void MarkBuilding(IEntity building)
	{
		vector mins, maxs, worldMins, worldMaxs;
		building.GetBounds(mins, maxs);
		building.GetWorldBounds(worldMins, worldMaxs);
		vector mat[4];
		building.GetWorldTransform(mat);

		for (float x = worldMins[0]; x <= worldMaxs[0]; x += m_fCell)
		{
			for (float z = worldMins[2]; z <= worldMaxs[2]; z += m_fCell)
			{
				int cell = CellAt(Vector(x, 0, z));
				if (cell < 0)
					continue;

				vector offset = CellPosition(cell) - mat[3];
				offset[1] = 0;
				float localX = vector.Dot(offset, mat[0]);
				float localZ = vector.Dot(offset, mat[2]);
				if (localX >= mins[0] && localX <= maxs[0] && localZ >= mins[2] && localZ <= maxs[2])
					m_aBlocked[cell] = true;
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void BuildFloorPlan()
	{
		m_fCell = Math.Max(0.5, m_fRadius * 2 / 240);
		m_iSide = Math.Ceil(m_fRadius * 2 / m_fCell) + 2;
		m_vGridMin = GetOrigin() - Vector(m_iSide * m_fCell * 0.5, 0, m_iSide * m_fCell * 0.5);

		int total = m_iSide * m_iSide;
		m_aBlocked.Clear();
		m_aBlocked.Resize(total);
		m_aWallId.Clear();
		m_aWallId.Resize(total);
		m_aClearance.Clear();
		m_aClearance.Resize(total);
		m_aEdge.Clear();
		m_aEdge.Resize(total);
		m_aLabels.Clear();
		m_aLabels.Resize(total);
		for (int i = 0; i < total; i++)
		{
			m_aBlocked[i] = false;
			m_aWallId[i] = -1;
			m_aLabels[i] = 0;
			m_aEdge[i] = vector.DistanceXZ(CellPosition(i), GetOrigin()) >= m_fRadius - 1;
		}

		foreach (int number, EEF_GarrisonWall wall : m_aWalls)
			MarkWall(wall.m_vStart, wall.m_vEnd, Math.Max(wall.m_fThickness * 0.5, m_fCell * 0.75), number);

		// Gates count as shut, and as walls
		foreach (int gate, IEntity door : m_aGateDoors)
		{
			vector start, end;
			if (GateLine(door, start, end))
				MarkWall(start, end, m_fCell * 0.75, m_aWalls.Count() + gate);
		}

		foreach (IEntity root : m_aRoots)
		{
			if (Building.Cast(root) && !IsBarrier(root))
				MarkBuilding(root);
		}

		MeasureClearance();
	}

	//------------------------------------------------------------------------------------------------
	//! The two ends of a gate door at floor level
	protected bool GateLine(IEntity door, out vector start, out vector end)
	{
		vector centre, normal;
		if (!GetOpening(door, centre, normal))
			return false;

		vector mins, maxs;
		door.GetBounds(mins, maxs);
		float halfWidth = Math.Max(maxs[0] - mins[0], maxs[2] - mins[2]) * 0.5;
		vector across = Vector(-normal[2], 0, normal[0]);
		vector floorCentre = centre - Vector(0, (maxs[1] - mins[1]) * 0.5, 0);
		start = floorCentre - across * halfWidth;
		end = floorCentre + across * halfWidth;
		return true;
	}

	//------------------------------------------------------------------------------------------------
	protected void Relax(int cell, int column, int row, float cost)
	{
		if (column < 0 || row < 0 || column >= m_iSide || row >= m_iSide)
			return;

		float through = m_aClearance[row * m_iSide + column] + cost;
		if (through < m_aClearance[cell])
			m_aClearance[cell] = through;
	}

	//------------------------------------------------------------------------------------------------
	//! Distance from every cell to the nearest blocked one (two sweeps)
	protected void MeasureClearance()
	{
		int total = m_iSide * m_iSide;
		for (int i = 0; i < total; i++)
		{
			if (m_aBlocked[i])
				m_aClearance[i] = 0;
			else
				m_aClearance[i] = 1000;
		}

		float straight = m_fCell;
		float diagonal = m_fCell * 1.414;
		for (int forward = 0; forward < total; forward++)
		{
			int fx = forward % m_iSide;
			int fz = forward / m_iSide;
			Relax(forward, fx - 1, fz, straight);
			Relax(forward, fx, fz - 1, straight);
			Relax(forward, fx - 1, fz - 1, diagonal);
			Relax(forward, fx + 1, fz - 1, diagonal);
		}

		for (int backward = total - 1; backward >= 0; backward--)
		{
			int bx = backward % m_iSide;
			int bz = backward / m_iSide;
			Relax(backward, bx + 1, bz, straight);
			Relax(backward, bx, bz + 1, straight);
			Relax(backward, bx + 1, bz + 1, diagonal);
			Relax(backward, bx - 1, bz + 1, diagonal);
		}
	}

	//------------------------------------------------------------------------------------------------
	// COMPOUNDS
	//------------------------------------------------------------------------------------------------
	protected bool HasOpeningNear(vector middle)
	{
		foreach (EEF_GarrisonOpening other : m_aOpenings)
		{
			if (vector.DistanceXZ(middle, (other.m_vStart + other.m_vEnd) * 0.5) < 2.5)
				return true;
		}

		return false;
	}

	//------------------------------------------------------------------------------------------------
	//! A compound is open ground from which nearly every straight line meets a wall or building, with
	//! walls among them. Found as roomy cores first (so a narrow break does not join neighbours), then
	//! grown out to the walls. Gates count as shut.
	protected void FindCompounds()
	{
		m_aCompounds.Clear();
		m_mCompoundOfLabel.Clear();
		int total = m_iSide * m_iSide;
		float roomy = m_fMaxOpening * 0.5;

		// 1. Patches of roomy ground, where a circle as wide as the widest opening fits. A patch that
		//    reaches the rim is outside; any other is cut off by nothing wider than that opening.
		int next = OUTSIDE + 1;
		array<int> patch = {};
		for (int seed = 0; seed < total; seed++)
		{
			if (m_aLabels[seed] != 0 || m_aClearance[seed] < roomy)
				continue;

			patch.Clear();
			patch.Insert(seed);
			m_aLabels[seed] = -1;
			bool reachesRim;
			reachesRim = false;
			int head;
			head = 0;
			while (head < patch.Count())
			{
				int cell = patch[head];
				head++;
				if (m_aEdge[cell])
					reachesRim = true;

				for (int way = 0; way < 4; way++)
				{
					int beside = Neighbour(cell, way);
					if (beside < 0 || m_aLabels[beside] != 0 || m_aClearance[beside] < roomy)
						continue;

					m_aLabels[beside] = -1;
					patch.Insert(beside);
				}
			}

			int label = OUTSIDE;
			if (!reachesRim)
			{
				label = next;
				next++;
			}

			foreach (int member : patch)
				m_aLabels[member] = label;
		}

		// 2. Grow every patch out to the walls
		GrowPatches(roomy);
		JoinPatches(next);

		// 3. Largest first, keep each enclosed area that is big enough and has walls of its own
		array<ref array<int>> byLabel = {};
		for (int each = 0; each < next; each++)
			byLabel.Insert(new array<int>());

		for (int sorted = 0; sorted < total; sorted++)
		{
			if (m_aLabels[sorted] > OUTSIDE)
				byLabel[m_aLabels[sorted]].Insert(sorted);
		}

		array<int> order = {};
		for (int label = OUTSIDE + 1; label < next; label++)
		{
			int place = 0;
			while (place < order.Count() && byLabel[order[place]].Count() >= byLabel[label].Count())
				place++;

			order.InsertAt(label, place);
		}

		set<int> claimed = new set<int>();
		foreach (int candidate : order)
			ConsiderCompound(candidate, byLabel[candidate], claimed);
	}

	//------------------------------------------------------------------------------------------------
	//! \return the cell one step east, west, north or south (way 0 to 3), or -1 off the grid
	protected int Neighbour(int cell, int way)
	{
		int column = cell % m_iSide;
		if (way == 0)
		{
			if (column + 1 >= m_iSide)
				return -1;

			return cell + 1;
		}

		if (way == 1)
		{
			if (column == 0)
				return -1;

			return cell - 1;
		}

		if (way == 2)
		{
			if (cell + m_iSide >= m_iSide * m_iSide)
				return -1;

			return cell + m_iSide;
		}

		return cell - m_iSide;
	}

	//------------------------------------------------------------------------------------------------
	//! Spreads the patches over the remaining open ground, roomiest ground first, so that two patches
	//! meet at the narrowest part of whatever joins them
	protected void GrowPatches(float roomy)
	{
		array<int> front = {};
		int total = m_iSide * m_iSide;
		for (int i = 0; i < total; i++)
		{
			if (m_aLabels[i] > 0)
				front.Insert(i);
		}

		float level = roomy;
		while (true)
		{
			level -= m_fCell;
			if (level < MIN_HALF_WIDTH)
				level = MIN_HALF_WIDTH;

			array<int> waiting = {};
			int head;
			head = 0;
			while (head < front.Count())
			{
				int cell = front[head];
				head++;
				bool later;
				later = false;
				for (int way = 0; way < 4; way++)
				{
					int beside = Neighbour(cell, way);
					if (beside < 0 || m_aLabels[beside] != 0 || m_aClearance[beside] < MIN_HALF_WIDTH)
						continue;

					if (m_aClearance[beside] < level)
					{
						later = true;
						continue;
					}

					m_aLabels[beside] = m_aLabels[cell];
					front.Insert(beside);
				}

				if (later)
					waiting.Insert(cell);
			}

			front.Clear();
			front.Copy(waiting);
			if (level <= MIN_HALF_WIDTH)
				break;
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Areas parted only by a passage with a building beside it are one compound: a long building and
	//! the wall near its end should not cut a yard in two. A break with wall or gate on both sides
	//! still keeps areas apart.
	protected void JoinPatches(int labels)
	{
		array<int> parent = {};
		for (int each = 0; each < labels; each++)
			parent.Insert(each);

		int total = m_iSide * m_iSide;
		for (int cell = 0; cell < total; cell++)
		{
			int label = m_aLabels[cell];
			if (label <= OUTSIDE)
				continue;

			for (int way = 0; way < 4; way++)
			{
				int beside = Neighbour(cell, way);
				if (beside < 0 || m_aLabels[beside] <= OUTSIDE || m_aLabels[beside] == label)
					continue;

				int first = RootLabel(parent, label);
				int second = RootLabel(parent, m_aLabels[beside]);
				if (first != second && NearBuilding(cell))
					parent[second] = first;
			}
		}

		for (int member = 0; member < total; member++)
		{
			if (m_aLabels[member] > OUTSIDE)
				m_aLabels[member] = RootLabel(parent, m_aLabels[member]);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected int RootLabel(array<int> parent, int label)
	{
		while (parent[label] != label)
			label = parent[label];

		return label;
	}

	//------------------------------------------------------------------------------------------------
	//! A building (not a wall) within two cells
	protected bool NearBuilding(int cell)
	{
		int column = cell % m_iSide;
		int row = cell / m_iSide;
		for (int dz = -2; dz <= 2; dz++)
		{
			for (int dx = -2; dx <= 2; dx++)
			{
				if (column + dx < 0 || row + dz < 0 || column + dx >= m_iSide || row + dz >= m_iSide)
					continue;

				int near = (row + dz) * m_iSide + column + dx;
				if (m_aBlocked[near] && m_aWallId[near] < 0)
					return true;
			}
		}

		return false;
	}

	//------------------------------------------------------------------------------------------------
	//! Gives each compound's ground to it, and with it any building that touches that ground
	protected void AssignGround()
	{
		int total = m_iSide * m_iSide;
		m_aOwner.Clear();
		m_aOwner.Resize(total);
		array<int> queue = {};
		for (int cell = 0; cell < total; cell++)
		{
			m_aOwner[cell] = -1;
			int index;
			if (m_mCompoundOfLabel.Find(m_aLabels[cell], index))
			{
				m_aOwner[cell] = index;
				queue.Insert(cell);
			}
		}

		int head;
		while (head < queue.Count())
		{
			int from = queue[head];
			head++;
			for (int way = 0; way < 4; way++)
			{
				int beside = Neighbour(from, way);
				if (beside < 0 || m_aOwner[beside] >= 0 || !m_aBlocked[beside] || m_aWallId[beside] >= 0)
					continue;

				m_aOwner[beside] = m_aOwner[from];
				queue.Insert(beside);
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Drops every post that is neither on a compound's ground nor in one of its buildings. Guards at
	//! the entries and gates stay on both sides: with compounds found, only openings that lead into
	//! one get them.
	protected void KeepCompoundPosts()
	{
		int dropped;
		for (int i = m_aSpots.Count() - 1; i >= 0; i--)
		{
			if (m_aSpots[i].m_eType == EEF_EGarrisonPostType.GATE && !m_aCompounds.IsEmpty())
				continue;

			int cell = CellAt(m_aSpots[i].m_vFloor);
			if (cell >= 0 && m_aOwner[cell] >= 0)
				continue;

			m_aSpots.RemoveOrdered(i);
			dropped++;
		}

		Log(string.Format("[GarrisonScan] Compounds only: %1 positions outside the %2 compounds left out", dropped, m_aCompounds.Count()), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	//! Turns one enclosed area into a compound, unless it is too small or its walls are its neighbours'
	protected void ConsiderCompound(int label, array<int> cells, set<int> claimed)
	{
		if (cells.IsEmpty())
			return;

		vector sum;
		foreach (int counted : cells)
			sum += CellPosition(counted);

		vector centre = sum * (1.0 / cells.Count());
		centre[1] = GetWorld().GetSurfaceY(centre[0], centre[2]);
		float area = cells.Count() * m_fCell * m_fCell;
		if (area < m_fMinCompoundArea)
		{
			Log(string.Format("[GarrisonScan] Enclosed area at %1 ignored: %2 square metres is too small", centre, Math.Round(area)), LogLevel.NORMAL);
			return;
		}

		// What the edge of the area is made of
		int wallEdges, othersEdges, buildingEdges;
		set<int> walls = new set<int>();
		array<int> breaks = {};
		foreach (int cell : cells)
		{
			bool atBreak;
			atBreak = false;
			for (int way = 0; way < 4; way++)
			{
				int beside = Neighbour(cell, way);
				if (beside < 0)
					continue;

				int wall = m_aWallId[beside];
				if (wall >= 0)
				{
					wallEdges++;
					walls.Insert(wall);
					if (claimed.Contains(wall))
						othersEdges++;
				}
				else if (m_aBlocked[beside])
				{
					buildingEdges++;
				}
				else if (m_aLabels[beside] > 0 && m_aLabels[beside] != label)
				{
					atBreak = true;
				}
			}

			if (atBreak)
				breaks.Insert(cell);
		}

		if (wallEdges > 0 && othersEdges > wallEdges * OWN_WALL_LIMIT)
		{
			Log(string.Format("[GarrisonScan] Enclosed area at %1 ignored: its walls belong to the compounds beside it (%2 percent)", centre, othersEdges * 100 / wallEdges), LogLevel.NORMAL);
			return;
		}

		for (int k = 0; k < walls.Count(); k++)
			claimed.Insert(walls.Get(k));

		EEF_GarrisonCompound compound = new EEF_GarrisonCompound();
		compound.m_vCentre = centre;
		compound.m_fArea = area;
		int edges = wallEdges + buildingEdges + breaks.Count();
		if (edges > 0)
		{
			compound.m_iWallPercent = wallEdges * 100 / edges;
			compound.m_iOpenPercent = breaks.Count() * 100 / edges;
		}

		// Marks for drawing, the roomiest spot, and open ground for patrols
		int markEvery = Math.Max(1, Math.Round(4 / m_fCell));
		float roomiest = -1;
		array<vector> open = {};
		foreach (int member : cells)
		{
			vector position = CellPosition(member);
			position[1] = GetWorld().GetSurfaceY(position[0], position[2]);
			if (m_aClearance[member] > roomiest)
			{
				roomiest = m_aClearance[member];
				compound.m_vAnchor = position;
			}

			if (member % m_iSide % markEvery == 0 && member / m_iSide % markEvery == 0)
				compound.m_aMarks.Insert(position);

			if (m_aClearance[member] >= PATROL_CLEARANCE)
				open.Insert(position);
		}

		compound.m_fRoom = roomiest;

		// Patrol points: picked at random from the open ground, kept apart
		while (!open.IsEmpty() && compound.m_aPatrolPoints.Count() < PATROL_MAX_POINTS)
		{
			int pick = Math.RandomInt(0, open.Count());
			vector point = open[pick];
			open.Remove(pick);

			bool crowded;
			crowded = false;
			foreach (vector other : compound.m_aPatrolPoints)
			{
				if (vector.DistanceXZ(other, point) < PATROL_SPACING)
					crowded = true;
			}

			if (!crowded)
				compound.m_aPatrolPoints.Insert(point);
		}

		int index = m_aCompounds.Insert(compound);
		m_mCompoundOfLabel.Set(label, index);
		AddBreaks(breaks, index, compound.m_vAnchor);

		Log(string.Format("[GarrisonScan] Compound %1: %2 square metres round %3, %4 patrol points", index + 1, Math.Round(area), centre, compound.m_aPatrolPoints.Count()), LogLevel.NORMAL);
		Log(string.Format("[GarrisonScan] Compound %1: edge %2 percent wall, %3 percent open", index + 1, compound.m_iWallPercent, compound.m_iOpenPercent), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	//! Each run of touching break cells is one opening, as wide as the run is long
	protected void AddBreaks(array<int> breaks, int compound, vector inside)
	{
		set<int> loose = new set<int>();
		foreach (int cell : breaks)
			loose.Insert(cell);

		array<int> run = {};
		foreach (int first : breaks)
		{
			if (!loose.Contains(first))
				continue;

			run.Clear();
			run.Insert(first);
			loose.RemoveItem(first);
			int head;
			head = 0;
			while (head < run.Count())
			{
				int at = run[head];
				head++;
				for (int dz = -1; dz <= 1; dz++)
				{
					for (int dx = -1; dx <= 1; dx++)
					{
						int touching = at + dz * m_iSide + dx;
						if (loose.Contains(touching))
						{
							loose.RemoveItem(touching);
							run.Insert(touching);
						}
					}
				}
			}

			vector start = CellPosition(first);
			vector end = start;
			float widest;
			widest = 0;
			for (int a = 0; a < run.Count(); a++)
			{
				for (int b = a + 1; b < run.Count(); b++)
				{
					float apart = vector.DistanceXZ(CellPosition(run[a]), CellPosition(run[b]));
					if (apart > widest)
					{
						widest = apart;
						start = CellPosition(run[a]);
						end = CellPosition(run[b]);
					}
				}
			}

			if (widest + m_fCell < MIN_OPENING)
				continue;

			EEF_GarrisonOpening opening = new EEF_GarrisonOpening();
			opening.m_vStart = start;
			opening.m_vEnd = end;
			opening.m_iCompound = compound;
			opening.m_vInsideTowards = inside;
			SnapToWalls(opening);
			if (!HasOpeningNear((opening.m_vStart + opening.m_vEnd) * 0.5))
				m_aOpenings.Insert(opening);
		}
	}

	//------------------------------------------------------------------------------------------------
	//! A route round the inside of a compound's edge. The edge of its walkable ground is followed cell
	//! by cell, then reduced to its corners: a straight wall is one leg, however long.
	protected void BuildPerimeter(int index, EEF_GarrisonCompound compound)
	{
		compound.m_aPerimeter.Clear();

		array<int> ground = {};
		array<bool> members = {};
		LargestWalkableArea(index, ground, members);
		if (ground.IsEmpty())
			return;

		array<int> edge = {};
		TraceEdge(ground[0], members, ground.Count(), edge);

		int length = edge.Count();
		if (length < 3)
			return;

		// A loop is cut in two at the point furthest from its start, and each half reduced
		int far;
		float furthest;
		for (int i = 1; i < length; i++)
		{
			float distance = vector.DistanceXZ(CellPosition(edge[0]), CellPosition(edge[i]));
			if (distance > furthest)
			{
				furthest = distance;
				far = i;
			}
		}

		array<int> corners = {};
		FindCorners(index, edge, 0, far, corners);
		FindCorners(index, edge, far, length, corners);

		// The edge hugs the walls: step each corner out where there is room and the legs stay clear
		for (int turn = 0; turn < corners.Count(); turn++)
		{
			int roomier = Roomier(index, corners[turn]);
			if (roomier == corners[turn])
				continue;

			vector moved = CellPosition(roomier);
			vector previous = CellPosition(corners[(turn + corners.Count() - 1) % corners.Count()]);
			vector following = CellPosition(corners[(turn + 1) % corners.Count()]);
			if (IsLegClear(index, previous, moved) && IsLegClear(index, moved, following))
				corners[turn] = roomier;
		}

		// Drop a corner crowding the one before it, where the way past is still clear
		for (int at = corners.Count() - 1; at >= 0 && corners.Count() > 3; at--)
		{
			int count = corners.Count();
			vector here = CellPosition(corners[at]);
			vector before = CellPosition(corners[(at + count - 1) % count]);
			vector after = CellPosition(corners[(at + 1) % count]);
			if (vector.DistanceXZ(here, before) < PERIMETER_SHORTEST_LEG && IsLegClear(index, before, after))
				corners.RemoveOrdered(at);
		}

		foreach (int corner : corners)
		{
			vector point = CellPosition(corner);
			point[1] = GetWorld().GetSurfaceY(point[0], point[2]);
			compound.m_aPerimeter.Insert(point);
		}

		Log(string.Format("[GarrisonScan] Compound %1: perimeter route of %2 points", index + 1, compound.m_aPerimeter.Count()), LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	//! Adds the corners of a stretch of edge, up to and including its end (not its start). A stretch is
	//! one leg when the edge stays close to the straight line and the line can be walked; otherwise it
	//! is split where it strays furthest. Positions run on past the end of the list back to its start.
	protected void FindCorners(int index, array<int> edge, int from, int to, array<int> corners)
	{
		int length = edge.Count();
		vector start = CellPosition(edge[from % length]);
		vector end = CellPosition(edge[to % length]);

		if (to - from > 1)
		{
			vector leg = end - start;
			leg[1] = 0;
			float legSquared = leg[0] * leg[0] + leg[2] * leg[2];

			int worst = -1;
			float strays;
			for (int i = from + 1; i < to; i++)
			{
				vector point = CellPosition(edge[i % length]);
				float along;
				along = 0;
				if (legSquared > 0.01)
					along = Math.Clamp(((point[0] - start[0]) * leg[0] + (point[2] - start[2]) * leg[2]) / legSquared, 0, 1);

				float off = vector.DistanceXZ(point, start + leg * along);
				if (off > strays)
				{
					strays = off;
					worst = i;
				}
			}

			if (strays > PERIMETER_TOLERANCE || !IsLegClear(index, start, end))
			{
				if (worst < 0)
					worst = (from + to) / 2;

				FindCorners(index, edge, from, worst, corners);
				FindCorners(index, edge, worst, to, corners);
				return;
			}
		}

		corners.Insert(edge[to % length]);
	}

	//------------------------------------------------------------------------------------------------
	//! The nearby spot with the most room, up to the preferred distance from anything solid
	protected int Roomier(int index, int cell)
	{
		vector here = CellPosition(cell);
		int column = cell % m_iSide;
		int row = cell / m_iSide;
		int reach = Math.Ceil(PERIMETER_INSET / m_fCell);

		int best = cell;
		float bestRoom = Math.Min(m_aClearance[cell], PERIMETER_INSET);
		float bestAway;
		for (int dz = -reach; dz <= reach; dz++)
		{
			for (int dx = -reach; dx <= reach; dx++)
			{
				if (column + dx < 0 || row + dz < 0 || column + dx >= m_iSide || row + dz >= m_iSide)
					continue;

				int other = (row + dz) * m_iSide + column + dx;
				if (!IsRouteCell(index, other))
					continue;

				float room = Math.Min(m_aClearance[other], PERIMETER_INSET);
				float away = vector.DistanceXZ(here, CellPosition(other));
				if (room > bestRoom + 0.05 || (room > bestRoom - 0.05 && best != cell && away < bestAway))
				{
					best = other;
					bestRoom = room;
					bestAway = away;
				}
			}
		}

		return best;
	}

	//------------------------------------------------------------------------------------------------
	protected bool IsRouteCell(int index, int cell)
	{
		return m_aOwner[cell] == index && !m_aBlocked[cell] && m_aClearance[cell] >= PERIMETER_NARROW;
	}

	//------------------------------------------------------------------------------------------------
	//! The biggest joined piece of a compound's ground with room to walk. Its cells come back in grid
	//! order, so the first is on its outer edge.
	protected void LargestWalkableArea(int index, array<int> outCells, array<bool> outMembers)
	{
		int total = m_iSide * m_iSide;
		array<bool> visited = {};
		visited.Resize(total);
		outMembers.Resize(total);
		for (int i = 0; i < total; i++)
		{
			visited[i] = false;
			outMembers[i] = false;
		}

		array<int> best = {};
		array<int> piece = {};
		for (int seed = 0; seed < total; seed++)
		{
			if (visited[seed] || !IsRouteCell(index, seed))
				continue;

			piece.Clear();
			piece.Insert(seed);
			visited[seed] = true;
			int head;
			head = 0;
			while (head < piece.Count())
			{
				int cell = piece[head];
				head++;
				for (int way = 0; way < 4; way++)
				{
					int beside = Neighbour(cell, way);
					if (beside < 0 || visited[beside] || !IsRouteCell(index, beside))
						continue;

					visited[beside] = true;
					piece.Insert(beside);
				}
			}

			if (piece.Count() > best.Count())
			{
				best.Clear();
				best.Copy(piece);
			}
		}

		// The seed of a piece is its first cell in grid order, and sits at the front of the list
		foreach (int member : best)
		{
			outCells.Insert(member);
			outMembers[member] = true;
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Walks round the outside of an area (Moore neighbour tracing): from each edge cell, look round
	//! it clockwise from where we came and step to the first cell that belongs to the area
	protected void TraceEdge(int first, array<bool> members, int count, array<int> outEdge)
	{
		array<int> stepX = {-1, -1, 0, 1, 1, 1, 0, -1};
		array<int> stepZ = {0, -1, -1, -1, 0, 1, 1, 1};

		int current = first;
		int from = 0;	// The first cell has nothing to its west
		int second = -1;
		outEdge.Insert(first);

		for (int steps = 0; steps < count * 4; steps++)
		{
			int column = current % m_iSide;
			int row = current / m_iSide;
			int next = -1;
			int found = -1;
			for (int turn = 1; turn <= 8; turn++)
			{
				int way = (from + turn) % 8;
				int x = column + stepX[way];
				int z = row + stepZ[way];
				if (x < 0 || z < 0 || x >= m_iSide || z >= m_iSide || !members[z * m_iSide + x])
					continue;

				next = z * m_iSide + x;
				found = way;
				break;
			}

			if (next < 0)
				return;

			// Back at the start and about to go round again
			if (current == first && next == second)
				return;

			if (second < 0)
				second = next;

			// Where we came from, seen from the new cell: the last empty cell looked at
			int before = (found + 7) % 8;
			int backX = column + stepX[before] - next % m_iSide;
			int backZ = row + stepZ[before] - next / m_iSide;
			from = 0;
			for (int way2 = 0; way2 < 8; way2++)
			{
				if (stepX[way2] == backX && stepZ[way2] == backZ)
					from = way2;
			}

			current = next;
			outEdge.Insert(current);
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Whether a straight walk stays on the compound's ground, clear of anything solid
	protected bool IsLegClear(int index, vector start, vector end)
	{
		int samples = Math.Ceil(vector.DistanceXZ(start, end) / (m_fCell * 0.5)) + 1;
		for (int i = 0; i <= samples; i++)
		{
			float along = i;
			along /= samples;
			int cell = CellAt(start + (end - start) * along);
			if (cell < 0 || m_aOwner[cell] != index || m_aBlocked[cell] || m_aClearance[cell] < PERIMETER_NARROW - 0.4)
				return false;
		}

		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! \return whether a position is on a compound's ground or in one of its buildings
	bool IsInCompound(vector position, int compound)
	{
		int cell = CellAt(position);
		return cell >= 0 && cell < m_aOwner.Count() && m_aOwner[cell] == compound;
	}

	//------------------------------------------------------------------------------------------------
	//! \return the compound a point lies in, or -1
	protected int CompoundAt(vector position)
	{
		int cell = CellAt(position);
		if (cell < 0)
			return -1;

		int index;
		if (!m_mCompoundOfLabel.Find(m_aLabels[cell], index))
			return -1;

		return index;
	}

	//------------------------------------------------------------------------------------------------
	//! The floor plan pads walls, so measure the true width with traces and sit the line on the ground
	protected void SnapToWalls(EEF_GarrisonOpening opening)
	{
		vector middle = (opening.m_vStart + opening.m_vEnd) * 0.5;
		middle[1] = GetWorld().GetSurfaceY(middle[0], middle[2]);
		vector lift = Vector(0, 0.8, 0);

		vector ends[2];
		ends[0] = opening.m_vStart;
		ends[1] = opening.m_vEnd;
		for (int i = 0; i < 2; i++)
		{
			vector direction = ends[i] - middle;
			direction[1] = 0;
			float planned = direction.Length();
			if (planned < 0.1)
				continue;

			direction.Normalize();
			float reached = Trace(middle + lift, middle + lift + direction * (planned + 1.2), m_aGateParts);
			if (reached < planned + 1.15)
				planned = reached;

			ends[i] = middle + direction * planned;
		}

		opening.m_vStart = ends[0];
		opening.m_vEnd = ends[1];
	}

	//------------------------------------------------------------------------------------------------
	protected void FindOpenings()
	{
		m_aOpenings.Clear();
		BuildFloorPlan();
		Lap("floor plan");
		FindCompounds();
		AssignGround();
		foreach (int number, EEF_GarrisonCompound compound : m_aCompounds)
			BuildPerimeter(number, compound);

		Lap("compounds");
		AddGates();
		Lap("gates");
	}

	//------------------------------------------------------------------------------------------------
	//! Marks the openings that have a gate in them, and adds any gate that is not in one
	protected void AddGates()
	{
		foreach (IEntity door : m_aGateDoors)
		{
			vector start, end;
			if (!GateLine(door, start, end))
				continue;

			vector floorCentre = (start + end) * 0.5;
			if (vector.DistanceXZ(floorCentre, GetOrigin()) > m_fRadius)
				continue;

			vector across = end - start;
			float halfWidth = across.Length() * 0.5;
			vector through = Vector(-across[2], 0, across[0]);
			through.Normalize();

			// The compound on either side of the gate
			int compound = -1;
			for (int step = 1; step <= 3 && compound < 0; step++)
			{
				compound = CompoundAt(floorCentre + through * (step * 1.2));
				if (compound < 0)
					compound = CompoundAt(floorCentre - through * (step * 1.2));
			}

			bool merged = false;
			foreach (EEF_GarrisonOpening existing : m_aOpenings)
			{
				vector middle = (existing.m_vStart + existing.m_vEnd) * 0.5;
				float reach = vector.DistanceXZ(existing.m_vStart, existing.m_vEnd) * 0.5 + halfWidth + 0.5;
				if (vector.DistanceXZ(middle, floorCentre) > reach)
					continue;

				existing.m_bGate = true;
				// Second leaf of a double gate: stretch the opening over both
				if (existing.m_bGateOnly)
					Stretch(existing, start, end);

				merged = true;
				break;
			}

			// With compounds found, a gate that leads into none of them is not an entry
			if (merged || (compound < 0 && !m_aCompounds.IsEmpty()))
				continue;

			EEF_GarrisonOpening gate = new EEF_GarrisonOpening();
			gate.m_vStart = start;
			gate.m_vEnd = end;
			gate.m_bGate = true;
			gate.m_bGateOnly = true;
			gate.m_iCompound = compound;
			gate.m_vInsideTowards = GetOrigin();
			if (compound >= 0)
				gate.m_vInsideTowards = m_aCompounds[compound].m_vAnchor;

			m_aOpenings.Insert(gate);
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Sets an opening to the two points furthest apart among its own ends and two more
	protected void Stretch(EEF_GarrisonOpening opening, vector first, vector second)
	{
		vector points[4];
		points[0] = opening.m_vStart;
		points[1] = opening.m_vEnd;
		points[2] = first;
		points[3] = second;

		float widest;
		for (int a = 0; a < 4; a++)
		{
			for (int b = a + 1; b < 4; b++)
			{
				float width = vector.DistanceXZ(points[a], points[b]);
				if (width <= widest)
					continue;

				widest = width;
				opening.m_vStart = points[a];
				opening.m_vEnd = points[b];
			}
		}
	}

	//------------------------------------------------------------------------------------------------
	//! Relates each opening to the roads, picks the main entry and places a post inside each entry
	protected void ClassifyEntries()
	{
		foreach (EEF_GarrisonOpening opening : m_aOpenings)
			opening.m_sLabel = "ENTRY";

		// Each compound's main entry: its widest gate, or with no gate its widest break
		foreach (int number, EEF_GarrisonCompound compound : m_aCompounds)
		{
			EEF_GarrisonOpening best = null;
			float bestScore = -1;
			foreach (EEF_GarrisonOpening candidate : m_aOpenings)
			{
				if (candidate.m_iCompound != number)
					continue;

				float score = vector.DistanceXZ(candidate.m_vStart, candidate.m_vEnd);
				if (candidate.m_bGate)
					score += 1000;

				if (score > bestScore)
				{
					bestScore = score;
					best = candidate;
				}
			}

			if (best)
				best.m_sLabel = "MAIN ENTRY";
		}

		foreach (EEF_GarrisonOpening entry : m_aOpenings)
		{
			vector centre = (entry.m_vStart + entry.m_vEnd) * 0.5;
			vector line = entry.m_vEnd - entry.m_vStart;
			vector inward = Vector(-line[2], 0, line[0]);
			inward.Normalize();
			if (vector.Dot(inward, entry.m_vInsideTowards - centre) < 0)
				inward = -inward;

			// The floor plan knows better than the direction to the compound's middle
			if (entry.m_iCompound >= 0 && CompoundAt(centre - inward * 2.5) == entry.m_iCompound && CompoundAt(centre + inward * 2.5) != entry.m_iCompound)
				inward = -inward;

			vector start = entry.m_vStart;
			vector end = entry.m_vEnd;
			start[1] = GetWorld().GetSurfaceY(start[0], start[2]);
			end[1] = GetWorld().GetSurfaceY(end[0], end[2]);

			// Further out than at a door: walls and gate posts are thicker than door frames
			array<float> beside = {0.6, 0.35, 1.0};
			array<float> depth = {1.0, 0.75, 1.5};
			vector raised = centre + Vector(0, 1.2, 0);

			if (m_eGuardSide != EEF_EGarrisonGuardSide.OUTSIDE)
				FlankPosts(start, end, inward, raised - inward * 4, m_aGateParts, beside, depth, EEF_EGarrisonPostType.GATE);

			if (m_eGuardSide != EEF_EGarrisonGuardSide.INSIDE)
				FlankPosts(start, end, -inward, raised - inward * 20, m_aGateParts, beside, depth, EEF_EGarrisonPostType.GATE);
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void ReportEntries()
	{
		Log(string.Format("[GarrisonScan] Wall pieces: %1, gate doors: %2, compounds: %3, openings: %4", m_aWalls.Count(), m_aGateDoors.Count(), m_aCompounds.Count(), m_aOpenings.Count()), LogLevel.NORMAL);

		foreach (EEF_GarrisonOpening opening : m_aOpenings)
		{
			vector middle = (opening.m_vStart + opening.m_vEnd) * 0.5;
			Log(string.Format("[GarrisonScan] %1 into compound %2 at %3, %4 m wide, gate %5", opening.m_sLabel, opening.m_iCompound + 1, middle, vector.DistanceXZ(opening.m_vStart, opening.m_vEnd), opening.m_bGate), LogLevel.NORMAL);
		}
	}

	//------------------------------------------------------------------------------------------------
	// REPORT
	//------------------------------------------------------------------------------------------------
	protected void Report(int buildings, int windows, int doors, int ladders, int milliseconds)
	{
		int good, weak, entries, gates, inner, roofs, sentries;
		array<float> heights = {};
		foreach (EEF_GarrisonPost spot : m_aSpots)
		{
			switch (spot.m_eType)
			{
				case EEF_EGarrisonPostType.WINDOW_GOOD: good++; heights.Insert(spot.m_vFloor[1]); break;
				case EEF_EGarrisonPostType.WINDOW_WEAK: weak++; heights.Insert(spot.m_vFloor[1]); break;
				case EEF_EGarrisonPostType.ENTRY: entries++; break;
				case EEF_EGarrisonPostType.GATE: gates++; break;
				case EEF_EGarrisonPostType.DOOR: inner++; break;
				case EEF_EGarrisonPostType.ROOF: roofs++; break;
				case EEF_EGarrisonPostType.SENTRY: sentries++; break;
			}
		}

		Log(string.Format("[GarrisonScan] At %1 radius %2: %3 buildings, %4 windows, %5 doors, %6 ladders (%7 ms)", GetOrigin(), m_fRadius, buildings, windows, doors, ladders, milliseconds), LogLevel.NORMAL);
		Log(string.Format("[GarrisonScan] Posts: %1 good window, %2 weak window, %3 outside door, %4 gate, %5 inside door, %6 roof", good, weak, entries, gates, inner, roofs), LogLevel.NORMAL);
		Log(string.Format("[GarrisonScan] Built-in sentry posts: %1. Firing windows: %2", sentries, m_iFiringWindows), LogLevel.NORMAL);
		foreach (string structureName, int copies : m_mStructures)
			Log(string.Format("[GarrisonScan] Structure %1: %2", structureName, copies), LogLevel.NORMAL);

		Log(string.Format("[GarrisonScan] Roofs with sentries: %1. Flat roofs with no ladder or door found: %2", m_iRoofsUsed, m_iRoofsNoAccess), LogLevel.NORMAL);
		foreach (string objectName, int hits : m_mObjectsUnderfoot)
			Log(string.Format("[GarrisonScan] Treated as an object underfoot - %1: %2", objectName, hits), LogLevel.NORMAL);

		foreach (string reason, int count : m_mRejects)
			Log(string.Format("[GarrisonScan] Rejected windows - %1: %2", reason, count), LogLevel.NORMAL);

		foreach (string why, int skipped : m_mPassedOver)
			Log(string.Format("[GarrisonScan] Door and entry positions passed over - %1: %2", why, skipped), LogLevel.NORMAL);

		// Group window posts into floors: a new floor starts 1.6 m above the previous floor's lowest post
		heights.Sort();
		int floors, onFloor;
		float base;
		foreach (float height : heights)
		{
			if (floors == 0 || height - base > 1.6)
			{
				if (floors > 0)
					Log(string.Format("[GarrisonScan] Floor %1 at height %2: %3 window posts", floors, base, onFloor), LogLevel.NORMAL);

				floors++;
				base = height;
				onFloor = 0;
			}

			onFloor++;
		}

		if (floors > 0)
			Log(string.Format("[GarrisonScan] Floor %1 at height %2: %3 window posts", floors, base, onFloor), LogLevel.NORMAL);

		m_sSummary = string.Format("PROBE: %1 good, %2 weak, %3 door, %4 gate, %5 inner, %6 roof, %7 sentry, %8 floors", good, weak, entries, gates, inner, roofs, sentries, floors);
	}
}
