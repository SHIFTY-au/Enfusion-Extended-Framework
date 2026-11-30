// ============================================================
// EEF_GarrisonProbeEntity.c
// Enfusion Extended Framework - Garrison: editor preview
// Shows in the World Editor what EEF_GarrisonScanner finds, which is what
// EEF_GarrisonComponent has to choose from in a mission.
//
// Drop the probe near a building in the World Editor. It reads the
// windows and doors inside its radius, works out where a guard could
// stand, and draws the result. It spawns no AI and changes nothing.
//
// Drawing happens in the World Editor only. With an EEF_GarrisonComponent on
// the probe, a mission scans with the probe's settings and places soldiers, so
// what is drawn is what they choose from.
//
//   Green  - window post with a long view
//   Yellow - window post with a short view
//   Blue   - beside an outside door
//   Orange - beside a compound entry or gate
//   Violet - beside an inside door (Interior Doorways)
//   White  - sentry near the edge of a flat roof reached by a ladder or a door
//   Pink   - a sentry post built into the structure by the game (guard towers, guard houses)
//   Red    - rejected window (only with Show Rejected)
//
// Compounds: use a radius that reaches past every wall of theirs. An area is a
// compound when nothing wider than Max Opening connects it to the rim of the
// scan, it is at least Min Compound Area, and its walls are not just those of
// the compounds beside it. Its breaks and gates are its entries.
//   Coloured ticks and balls - a compound's ground and patrol points
//   Magenta line             - entry, labelled MAIN ENTRY or ENTRY
//
// Not checked: navmesh. A drawn post may be one AI cannot walk to.
// A new scan runs shortly after the probe is moved or a setting changes.
// ============================================================

[EntityEditorProps(category: "EEF/Garrison", description: "Draws the guard positions a garrison would find within its radius. Add EEF_GarrisonComponent to place soldiers on them in a mission.")]
class EEF_GarrisonProbeEntityClass : GenericEntityClass
{
}

class EEF_GarrisonProbeEntity : GenericEntity
{
	[Attribute("30", UIWidgets.Slider, "Search radius in metres.", "5 150 1")]
	protected float m_fRadius;

	[Attribute("1.0", UIWidgets.Slider, "How far back from a window a post stands.", "0.5 2.5 0.1")]
	protected float m_fWindowSetback;

	[Attribute("25", UIWidgets.Slider, "Average view in metres needed for a window post to count as good.", "5 100 1")]
	protected float m_fGoodView;

	[Attribute("0", UIWidgets.CheckBox, "Also mark rejected windows.")]
	protected bool m_bShowRejected;

	[Attribute("1", UIWidgets.CheckBox, "Draw markers through walls.")]
	protected bool m_bThroughWalls;

	[Attribute("0", UIWidgets.CheckBox, "On the next scan, also list every apartment block on the map in the log (slow).")]
	protected bool m_bListApartments;

	[Attribute("12", UIWidgets.Slider, "Widest break in a wall that still leaves an area enclosed, in metres.", "2 25 1")]
	protected float m_fMaxOpening;

	[Attribute("400", UIWidgets.Slider, "Smallest enclosed area that counts as a compound, in square metres.", "50 3000 50")]
	protected float m_fMinCompoundArea;

	[Attribute("0", UIWidgets.CheckBox, "Only keep positions inside a compound. The radius must still reach past all its walls.")]
	protected bool m_bCompoundsOnly;

	[Attribute("0", UIWidgets.CheckBox, "Draw every wall and fence line that was read.")]
	protected bool m_bShowWalls;

	[Attribute("1", UIWidgets.CheckBox, "Draw compounds, their perimeter routes (joined up) and patrol points.")]
	protected bool m_bShowCompounds;

	[Attribute("0", UIWidgets.ComboBox, "Which side of an outside door or compound entry gets guards.", "", ParamEnumArray.FromEnum(EEF_EGarrisonGuardSide))]
	protected EEF_EGarrisonGuardSide m_eGuardSide;

	[Attribute("1", UIWidgets.CheckBox, "Also place guards beside inside doors.")]
	protected bool m_bInteriorDoors;

	[Attribute("0", UIWidgets.CheckBox, "Also place sentries on flat roofs with no ladder or door found.")]
	protected bool m_bRoofsWithoutAccess;

	//------------------------------------------------------------------------------------------------
	//! Copies the settings that change what a scan finds
	void ApplySettings(EEF_GarrisonScanner scanner)
	{
		scanner.m_fRadius = m_fRadius;
		scanner.m_fWindowSetback = m_fWindowSetback;
		scanner.m_fGoodView = m_fGoodView;
		scanner.m_fMaxOpening = m_fMaxOpening;
		scanner.m_fMinCompoundArea = m_fMinCompoundArea;
		scanner.m_bCompoundsOnly = m_bCompoundsOnly;
		scanner.m_eGuardSide = m_eGuardSide;
		scanner.m_bInteriorDoors = m_bInteriorDoors;
		scanner.m_bRoofsWithoutAccess = m_bRoofsWithoutAccess;
	}

#ifdef WORKBENCH
	protected ref array<ref DebugTextWorldSpace> m_aOpeningLabels = {};
	protected ref array<ref DebugTextWorldSpace> m_aCompoundLabels = {};

	protected ref array<string> m_aApartments = {};

	protected ref DebugTextWorldSpace m_Label;

	protected string m_sPendingKey;

	protected string m_sScannedKey;

	protected int m_iPendingSince;
	protected ref EEF_GarrisonScanner m_Scanner;

	//------------------------------------------------------------------------------------------------
	void EEF_GarrisonProbeEntity(IEntitySource src, IEntity parent)
	{
	}

	//------------------------------------------------------------------------------------------------
	//! Without this the editor does not call the update for an entity that has no visible shape
	override int _WB_GetAfterWorldUpdateSpecs(IEntitySource src)
	{
		return EEntityFrameUpdateSpecs.CALL_ALWAYS;
	}

	//------------------------------------------------------------------------------------------------
	override void _WB_AfterWorldUpdate(float timeSlice)
	{
		if (GetGame() && GetGame().InPlayMode())
		{
			m_Label = null;
			return;
		}

		string key = string.Format("%1|%2|%3|%4|%5|%6", GetOrigin(), m_fRadius, m_fWindowSetback, m_fGoodView, m_bListApartments, m_fMaxOpening);
		key += string.Format("|%1|%2|%3|%4|%5", m_eGuardSide, m_bInteriorDoors, m_bRoofsWithoutAccess, m_fMinCompoundArea, m_bCompoundsOnly);
		int now = System.GetTickCount();
		if (key != m_sPendingKey)
		{
			m_sPendingKey = key;
			m_iPendingSince = now;
		}
		else if (key != m_sScannedKey && now - m_iPendingSince > 700)
		{
			m_sScannedKey = key;
			RunScan();
		}

		Draw();
	}

	//------------------------------------------------------------------------------------------------
	//! Each compound in its own colour: ticks over its ground, balls at its patrol points
	protected void DrawCompounds(ShapeFlags flags)
	{
		m_aCompoundLabels.Clear();
		if (!m_bShowCompounds)
			return;

		array<int> colours = {ARGB(255, 80, 200, 255), ARGB(255, 255, 190, 60), ARGB(255, 150, 255, 120), ARGB(255, 255, 120, 120), ARGB(255, 200, 160, 255), ARGB(255, 120, 255, 220)};
		foreach (int number, EEF_GarrisonCompound compound : m_Scanner.m_aCompounds)
		{
			int colour = colours[number % colours.Count()];
			foreach (vector mark : compound.m_aMarks)
				Shape.Create(ShapeType.LINE, colour, ShapeFlags.ONCE, mark + Vector(0, 0.05, 0), mark + Vector(0, 0.45, 0));

			foreach (vector point : compound.m_aPatrolPoints)
				Shape.CreateSphere(colour, flags, point + Vector(0, 0.5, 0), 0.35);

			vector lift = Vector(0, 0.8, 0);
			int count = compound.m_aPerimeter.Count();
			foreach (int step, vector corner : compound.m_aPerimeter)
				Shape.CreateArrow(corner + lift, compound.m_aPerimeter[(step + 1) % count] + lift, 0.5, colour, flags);

			string text = string.Format("COMPOUND %1: %2 m2, wall %3, open %4", number + 1, Math.Round(compound.m_fArea), compound.m_iWallPercent, compound.m_iOpenPercent);
			vector at = compound.m_vCentre;
			m_aCompoundLabels.Insert(DebugTextWorldSpace.Create(GetWorld(), text, DebugTextFlags.CENTER | DebugTextFlags.FACE_CAMERA, at[0], at[1] + 6, at[2], 14.0, colour, 0xAA000000));
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void DrawWallsAndOpenings(ShapeFlags flags)
	{
		if (m_bShowWalls)
		{
			foreach (EEF_GarrisonWall wall : m_Scanner.m_aWalls)
				Shape.Create(ShapeType.LINE, ARGB(255, 200, 200, 200), flags, wall.m_vStart + Vector(0, 1, 0), wall.m_vEnd + Vector(0, 1, 0));
		}

		m_aOpeningLabels.Clear();
		foreach (EEF_GarrisonOpening opening : m_Scanner.m_aOpenings)
		{
			int colour = ARGB(255, 230, 60, 230);
			vector height = Vector(0, 1.2, 0);
			vector middle = (opening.m_vStart + opening.m_vEnd) * 0.5;
			Shape.Create(ShapeType.LINE, colour, flags, opening.m_vStart + height, opening.m_vEnd + height);
			Shape.Create(ShapeType.LINE, colour, flags, opening.m_vStart, opening.m_vStart + height * 2);
			Shape.Create(ShapeType.LINE, colour, flags, opening.m_vEnd, opening.m_vEnd + height * 2);

			string text = string.Format("%1 %2 m", opening.m_sLabel, Math.Round(vector.DistanceXZ(opening.m_vStart, opening.m_vEnd)));
			m_aOpeningLabels.Insert(DebugTextWorldSpace.Create(GetWorld(), text, DebugTextFlags.CENTER | DebugTextFlags.FACE_CAMERA, middle[0], middle[1] + 3.2, middle[2], 11.0, colour, 0xAA000000));
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void ListApartments()
	{
		m_aApartments.Clear();
		vector mins, maxs;
		GetWorld().GetBoundBox(mins, maxs);
		GetWorld().QueryEntitiesByAABB(mins, maxs, CollectApartment);

		Print(string.Format("[GarrisonProbe] Apartment blocks on the map: %1", m_aApartments.Count()), LogLevel.NORMAL);
		foreach (string line : m_aApartments)
			Print("[GarrisonProbe] " + line, LogLevel.NORMAL);
	}

	//------------------------------------------------------------------------------------------------
	protected bool CollectApartment(IEntity entity)
	{
		if (!Building.Cast(entity) || entity.GetParent())
			return true;

		string prefabName = SCR_ResourceNameUtils.GetPrefabName(entity);
		if (prefabName.Contains("/Apartment") && !prefabName.Contains("Ruin"))
			m_aApartments.Insert(string.Format("%1 at %2", FilePath.StripPath(prefabName), entity.GetOrigin()));

		return true;
	}

	//------------------------------------------------------------------------------------------------
	// DRAW
	//------------------------------------------------------------------------------------------------
	protected void Draw()
	{
		ShapeFlags flags = ShapeFlags.ONCE;
		if (m_bThroughWalls)
			flags |= ShapeFlags.NOZBUFFER;

		vector origin = GetOrigin();

		// Search radius ring
		vector previous = origin + Vector(m_fRadius, 0.5, 0);
		for (int i = 1; i <= 48; i++)
		{
			float angle = i * Math.PI2 / 48;
			vector next = origin + Vector(Math.Cos(angle) * m_fRadius, 0.5, Math.Sin(angle) * m_fRadius);
			Shape.Create(ShapeType.LINE, ARGB(255, 255, 255, 255), ShapeFlags.ONCE, previous, next);
			previous = next;
		}

		if (!m_Scanner)
			return;

		DrawWallsAndOpenings(flags);
		DrawCompounds(flags);

		foreach (EEF_GarrisonPost spot : m_Scanner.m_aSpots)
		{
			if (spot.m_eType == EEF_EGarrisonPostType.REJECTED)
			{
				if (m_bShowRejected)
					Shape.CreateSphere(ARGB(255, 230, 40, 40), flags, spot.m_vFloor, 0.12);

				continue;
			}

			int colour = ARGB(255, 40, 220, 60);
			if (spot.m_eType == EEF_EGarrisonPostType.WINDOW_WEAK)
				colour = ARGB(255, 240, 220, 40);
			else if (spot.m_eType == EEF_EGarrisonPostType.ENTRY)
				colour = ARGB(255, 60, 140, 255);
			else if (spot.m_eType == EEF_EGarrisonPostType.GATE)
				colour = ARGB(255, 255, 140, 20);
			else if (spot.m_eType == EEF_EGarrisonPostType.DOOR)
				colour = ARGB(255, 175, 120, 255);
			else if (spot.m_eType == EEF_EGarrisonPostType.ROOF)
				colour = ARGB(255, 255, 255, 255);
			else if (spot.m_eType == EEF_EGarrisonPostType.SENTRY)
				colour = ARGB(255, 255, 50, 150);

			vector feet = spot.m_vFloor + Vector(0, 0.15, 0);
			vector eye = spot.m_vFloor + Vector(0, EEF_GarrisonScanner.EYE_HEIGHT, 0);
			Shape.CreateSphere(colour, flags, feet, 0.18);
			Shape.Create(ShapeType.LINE, colour, flags, feet, eye);
			Shape.CreateArrow(eye, eye + spot.m_vFace * 0.8, 0.15, colour, flags);
		}

		if (!m_Scanner.m_sSummary.IsEmpty())
			m_Label = DebugTextWorldSpace.Create(GetWorld(), m_Scanner.m_sSummary, DebugTextFlags.CENTER | DebugTextFlags.FACE_CAMERA, origin[0], origin[1] + 3, origin[2], 14.0, ARGB(255, 255, 255, 255), 0xAA000000);
	}

	//------------------------------------------------------------------------------------------------
	protected void RunScan()
	{
		if (!m_Scanner)
			m_Scanner = new EEF_GarrisonScanner();

		ApplySettings(m_Scanner);
		m_Scanner.m_bVerbose = true;
		m_Scanner.Scan(GetWorld(), GetOrigin());

		if (m_bListApartments)
			ListApartments();
	}
#endif
}
