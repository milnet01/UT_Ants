//=============================================================================
// UTARec -- UT_Ants UTA-0456. Sequences the scripted runs UTARec.ini lists and
// logs the player, tick by tick, for ut-record. UTARecPawn calls InputTick
// from its PlayerInput, so a run's clock is the player's own input tick.
//
// A run is one line: "<name> <x> <y> <z> <yaw>;<t> <keys>;...;end <t>",
// times in game seconds from the run's first tick, keys a string of
// F B L R J D W P A N, or "-" for none. ut-record writes the lines. A weapon
// run (UTA-0019 SS 4.7) adds parts before its steps: "aim <pitch>", "weapon
// <class>" (in hand before tick 0), "switch <class>" (carried; N raises it, N again the first)
// and "target <distance>" (a UTARecTarget that far ahead along the yaw).
// UTA-0468 adds "side <units>" (the target that far to the right as well),
// "give <class>" (a second copy, picked up as from the floor once the first
// is in hand) and "incoming <class>" (the target launches one at the player
// on tick 0).
// UTA-0465 adds the turn keys < > ^ _ (yaw left and right, pitch up and
// down), each turning the view "turn <units a second>" while held, 8192 by
// default; the W line logs the view they leave.
// UTA-0090 adds "water dry", "water wet" and "water air": the run may swim, and
// logs an S line a tick. A wet one starts swimming, still, at its pose; an air
// one starts falling from rest there.
//
// Log lines (format 1; docs/specs/UTA-0456-movement-recorder.md section 4.5):
//   UTAREC 1 BEGIN run=<name> map=<map> rate=<cap> pose=<x>,<y>,<z>,<yaw>
//   UTAREC 1 PAWN class=<class> <key>=<value> ...
//   UTAREC 1 T <tick> <time> <dt> <keys> <fwd> <strafe> <x> <y> <z> <vx> <vy> <vz> <ax> <ay> <az> <physics> <dodge> <anim> <base>
//   UTAREC 1 END run=<name> ticks=<n>
// and, in a weapon run, per tick before the T row it shares a tick with:
//   UTAREC 1 W <tick> <weapon> <state> <anim> <frame> <ammo> <pitch> <yaw> <eyeheight> <bFire> <bAltFire>
//   UTAREC 1 P <tick> <name> <class> <x> <y> <z> <vx> <vy> <vz> <physics>   (each projectile)
//   UTAREC 1 G <tick> <x> <y> <z> <vx> <vy> <vz> <physics> <health>          (the target)
// and, in a water run, per tick before the T row it shares a tick with:
//   UTAREC 1 S <tick> <state> <centre in water> <head> <feet> <PainTime> <pitch> <health>
// and whenever a pawn takes damage:
//   UTAREC 1 D <tick> <time> <victim> <instigator> <damage> <type> <hitx> <hity> <hitz>
//             <momx> <momy> <momz> <health0> <health1> <vx0> <vy0> <vz0> <vx1> <vy1> <vz1> <physics0>
//             <x> <y> <z>
//   UTAREC SKIP <name>, UTAREC START <x> <y> <z> <yaw>, UTAREC DONE
//=============================================================================
class UTARec expands Mutator config(UTARec);

// ut-record.py's MAX_STEPS and MAX_RUNS refuse more; change both sides together.
const MaxSteps = 32; // key lines a run
const MaxRuns = 64;  // runs a launch

var config string Runs[MaxRuns];
var config string MapName;
var config float Rate;      // the frame-rate cap this launch runs at
var config float K;         // what a held key leaves in its axis (section 4.6)
var config bool bCalibrate; // log the axes as received; run no script
var config float CalibrateSeconds;
var config float SettleSeconds; // still and walking this long before a run
var config float SkipSeconds;   // a pose that never settles is skipped

var int Index;      // the run in Runs
var int Phase;      // 0 between runs, 1 settling, 2 running
var float Waited, Still, StartTime;
var int Tick;
var string RunName;
var vector Pose;
var int PoseYaw;
var float StepTime[MaxSteps];
var string StepKeys[MaxSteps];
var int Steps;
var float EndTime;
var bool bStartsLogged;
var bool bRowDue; // InputTick returned a run's keys; LogTick writes their row
var int AimPitch;         // the run's view pitch, 65536 to a turn
var string WeaponClass;   // in hand before tick 0; "" for a movement run
var string SwitchClass;   // carried too, raised by N
var float TargetDist;     // a target this far ahead; 0 for none
var UTARecTarget Target;
var float TargetSide;     // the target this far right of the line ahead
var string GiveClass;     // a second copy picked up after the first; "" for none
var string IncomingClass; // a projectile the target launches at the player on tick 0; "" for none
var string Water;         // "dry", "wet", "air" or "moving" in a water run, else "" (UTA-0090)
var float TurnYaw, TurnPitch; // the turn keys' turn so far this run, 65536 to a turn
var float TurnRate;           // units a second a held turn key turns the view (UTA-0465)

// The next space-separated field of S, which loses it.
function string NextField(out string S)
{
	local int At;
	local string Field;

	while (Left(S, 1) == " ")
		S = Mid(S, 1);
	At = InStr(S, " ");
	if (At < 0)
	{
		Field = S;
		S = "";
	}
	else
	{
		Field = Left(S, At);
		S = Mid(S, At + 1);
	}
	return Field;
}

// The next ';'-separated part of S, which loses it.
function string NextPart(out string S)
{
	local int At;
	local string Part;

	At = InStr(S, ";");
	if (At < 0)
	{
		Part = S;
		S = "";
	}
	else
	{
		Part = Left(S, At);
		S = Mid(S, At + 1);
	}
	return Part;
}

function bool ParseRun(string Line)
{
	local string Part, Head;

	Head = NextPart(Line);
	RunName = NextField(Head);
	Pose.X = float(NextField(Head));
	Pose.Y = float(NextField(Head));
	Pose.Z = float(NextField(Head));
	PoseYaw = int(NextField(Head));
	Steps = 0;
	EndTime = -1;
	AimPitch = 0;
	WeaponClass = "";
	SwitchClass = "";
	TargetDist = 0;
	TargetSide = 0;
	GiveClass = "";
	IncomingClass = "";
	TurnRate = 8192;
	Water = "";
	while (Line != "")
	{
		Part = NextPart(Line);
		Head = NextField(Part);
		if (Head == "end")
			EndTime = float(NextField(Part));
		else if (Head == "aim")
			AimPitch = int(NextField(Part)) & 65535;
		else if (Head == "weapon")
			WeaponClass = NextField(Part);
		else if (Head == "switch")
			SwitchClass = NextField(Part);
		else if (Head == "target")
			TargetDist = float(NextField(Part));
		else if (Head == "side")
			TargetSide = float(NextField(Part));
		else if (Head == "give")
			GiveClass = NextField(Part);
		else if (Head == "incoming")
			IncomingClass = NextField(Part);
		else if (Head == "turn")
			TurnRate = float(NextField(Part));
		else if (Head == "water")
			Water = NextField(Part);
		else if (Steps < MaxSteps)
		{
			StepTime[Steps] = float(Head);
			StepKeys[Steps] = NextField(Part);
			Steps++;
		}
	}
	return Steps > 0 && EndTime > 0;
}

function string KeysAt(float T)
{
	local int i;
	local string Keys;

	Keys = "-";
	for (i = 0; i < Steps; i++)
		if (StepTime[i] <= T)
			Keys = StepKeys[i];
	return Keys;
}

function string Vec(vector V)
{
	return V.X$" "$V.Y$" "$V.Z;
}

function int BotCount()
{
	local Pawn P;
	local int N;

	for (P = Level.PawnList; P != None; P = P.nextPawn)
		if (P.IsA('Bot'))
			N++;
	return N;
}

// Gives P a weapon as DeathMatchPlus.GiveWeapon does, with full ammo; it is
// raised only when bRaise, so a carried one never switches in by priority.
function Weapon Give(UTARecPawn P, string ClassName, bool bRaise)
{
	local class<Weapon> C;
	local Weapon W;

	C = class<Weapon>(DynamicLoadObject(ClassName, class'Class'));
	if (C == None)
		return None;
	W = P.Spawn(C);
	if (W == None)
		return None;
	W.RespawnTime = 0.0;
	W.GiveTo(P);
	W.bHeldItem = true;
	W.GiveAmmo(P);
	if (W.AmmoType != None)
		W.AmmoType.AmmoAmount = W.AmmoType.MaxAmmo;
	W.SetSwitchPriority(P);
	if (bRaise)
		W.WeaponSet(P);
	W.AmbientGlow = 0;
	W.SetHand(P.Handedness);
	return W;
}

// A weapon run's kit: nothing but its weapons, and health no shot uses up.
function bool Equip(UTARecPawn P)
{
	local Inventory Inv, Next;

	for (Inv = P.Inventory; Inv != None; Inv = Next)
	{
		Next = Inv.Inventory;
		Inv.Destroy();
	}
	P.Weapon = None;
	P.PendingWeapon = None;
	P.Health = 10000;
	if (WeaponClass == "")
		return true;
	if (Give(P, WeaponClass, true) == None)
		return false;
	if (GiveClass != "" && !PickUp(P, GiveClass))
		return false;
	return SwitchClass == "" || Give(P, SwitchClass, false) != None;
}

// A second copy of a carried weapon, offered as a pickup is
// (Inventory.Touch's HandlePickupQuery); the Enforcer becomes two. Ammo is
// filled again afterwards, as Give fills it.
function bool PickUp(UTARecPawn P, string ClassName)
{
	local class<Weapon> C;
	local Weapon W;

	C = class<Weapon>(DynamicLoadObject(ClassName, class'Class'));
	if (C == None || P.Inventory == None)
		return false;
	W = P.Spawn(C);
	if (W == None)
		return false;
	W.RespawnTime = 0.0;
	if (!P.Inventory.HandlePickupQuery(W))
		return false;
	if (W != None && !W.bDeleteMe)
		W.Destroy();
	if (P.Weapon != None && P.Weapon.AmmoType != None)
		P.Weapon.AmmoType.AmmoAmount = P.Weapon.AmmoType.MaxAmmo;
	return true;
}

// The target launches IncomingClass at the player's centre, from just
// outside its own cylinder. False, the run skipped, when the class does not load.
function bool LaunchIncoming(UTARecPawn P)
{
	local class<Projectile> C;
	local vector Dir;
	local Projectile Pr;

	if (IncomingClass == "" || Target == None)
		return true;
	C = class<Projectile>(DynamicLoadObject(IncomingClass, class'Class'));
	if (C == None)
	{
		SkipRun("no projectile "$IncomingClass);
		return false;
	}
	Dir = Normal(P.Location - Target.Location);
	Pr = Target.Spawn(C, Target,, Target.Location + 30 * Dir, rotator(Dir));
	if (Pr != None)
		Pr.Instigator = Target;
	return true;
}

// N: put down the weapon in hand and raise the carried one, as a number key does.
// Pressed again once the carried one is in hand, even still coming up, it
// raises the first weapon again (UTA-0502).
function SwitchNow(UTARecPawn P)
{
	local Weapon W;

	if (SwitchClass == "" || P.Weapon == None)
		return;
	W = Weapon(P.FindInventoryType(class<Weapon>(DynamicLoadObject(SwitchClass, class'Class'))));
	if (W != None && W == P.Weapon && WeaponClass != "")
		W = Weapon(P.FindInventoryType(class<Weapon>(DynamicLoadObject(WeaponClass, class'Class'))));
	if (W != None && W != P.Weapon)
	{
		P.PendingWeapon = W;
		P.Weapon.PutDown();
	}
}

function bool PlaceTarget()
{
	local vector At;

	if (Target != None)
		Target.Destroy();
	Target = None;
	if (TargetDist <= 0)
		return true;
	At = Pose + TargetDist * vector(rot(0,1,0) * PoseYaw)
		+ TargetSide * vector(rot(0,1,0) * ((PoseYaw + 16384) & 65535));
	Target = Spawn(class'UTARecTarget',,, At, rot(0,1,0) * ((PoseYaw + 32768) & 65535));
	if (Target == None)
		return false;
	Target.Rec = self;
	Target.SetPhysics(PHYS_Falling);
	return true;
}

function bool Ready(UTARecPawn P)
{
	local vector Off;

	if (Water == "wet")
		return P.Physics == PHYS_Swimming && P.IsInState('PlayerSwimming');
	if (Water == "air")
		return P.Physics == PHYS_Falling;
	if (Water == "moving") // a zone's current carries it (UTA-0684)
		return true;
	if (P.Physics != PHYS_Walking || VSize(P.Velocity) >= 1 || P.DodgeDir != DODGE_None)
		return false;
	Off = P.Location - Pose;
	Off.Z = 0;
	if (WeaponClass != "" && VSize(Off) > 5) // a weapon run's player pushed off its pose (UTA-0465)
		return false;
	if (WeaponClass != "" && Abs(P.EyeHeight - P.BaseEyeHeight) > 0.5) // its eye still shaken (UTA-0465)
		return false;
	if (WeaponClass != "" && (P.Weapon == None || !P.Weapon.IsInState('Idle')))
		return false;
	if (Enforcer(P.Weapon) != None && Enforcer(P.Weapon).SlaveEnforcer != None
		&& !Enforcer(P.Weapon).SlaveEnforcer.IsInState('Idle'))
		return false;
	return Target == None || (Target.Physics == PHYS_Walking && VSize(Target.Velocity) < 1);
}

function string PhysicsName(EPhysics Physics)
{
	return string(GetEnum(enum'EPhysics', Physics));
}

// A D line: a pawn took damage. Health and velocity are given from before
// TakeDamage ran; the pawn's own fields are after.
function LogDamage(Pawn Victim, Pawn By, int Damage, name Type, vector HitLocation, vector Momentum,
	int Health0, vector Velocity0, EPhysics Physics0)
{
	local string ByName;

	if (Phase != 2 || WeaponClass == "") // a movement recording has no D lines (UTA-0456 INV-9)
		return;
	if (By == None)
		ByName = "None";
	else
		ByName = string(By.Name);
	log("UTAREC 1 D "$Tick$" "$Level.TimeSeconds$" "$Victim.Name$" "$ByName$" "$Damage$" "$Type
		$" "$Vec(HitLocation)$" "$Vec(Momentum)$" "$Health0$" "$Victim.Health
		$" "$Vec(Velocity0)$" "$Vec(Victim.Velocity)$" "$PhysicsName(Physics0)$" "$Vec(Victim.Location));
}

// A weapon run's W, P and G lines for this tick.
function LogWeapon(UTARecPawn P)
{
	local Projectile Pr;
	local string WeaponName, Anim;
	local int Ammo;

	if (WeaponClass == "")
		return;
	WeaponName = "None";
	Anim = "None";
	Ammo = -1;
	if (P.Weapon != None)
	{
		WeaponName = string(P.Weapon.Class.Name)$" "$P.Weapon.GetStateName();
		Anim = string(P.Weapon.AnimSequence)$" "$P.Weapon.AnimFrame;
		if (P.Weapon.AmmoType != None)
			Ammo = P.Weapon.AmmoType.AmmoAmount;
	}
	else
		WeaponName = "None None";
	log("UTAREC 1 W "$Tick$" "$WeaponName$" "$Anim$" "$Ammo$" "$P.ViewRotation.Pitch$" "$P.ViewRotation.Yaw
		$" "$P.EyeHeight$" "$P.bFire$" "$P.bAltFire);
	foreach AllActors(class'Projectile', Pr)
		log("UTAREC 1 P "$Tick$" "$Pr.Name$" "$Pr.Class.Name$" "$Vec(Pr.Location)$" "$Vec(Pr.Velocity)
			$" "$PhysicsName(Pr.Physics));
	if (Target != None)
		log("UTAREC 1 G "$Tick$" "$Vec(Target.Location)$" "$Vec(Target.Velocity)$" "$PhysicsName(Target.Physics)
			$" "$Target.Health);
}

function LogStarts()
{
	local NavigationPoint N;

	for (N = Level.NavigationPointList; N != None; N = N.nextNavigationPoint)
		if (N.IsA('PlayerStart'))
			log("UTAREC START "$Vec(N.Location)$" "$N.Rotation.Yaw);
	bStartsLogged = true;
}

// Ends the run in hand unrecorded, saying why, and moves to the next.
function SkipRun(string Why)
{
	log("UTAREC SKIP "$RunName$" "$Why);
	Phase = 0;
	Index++;
}

// Called once per player input tick. Returns the keys held this tick, or ""
// when no run is active (the player's own input is left alone).
function string InputTick(UTARecPawn P, float DeltaTime)
{
	if (!bStartsLogged)
		LogStarts();
	if (P.IsInState('PlayerWaiting'))
	{
		P.bReadyToPlay = true; // as a click on Fire would; the match then starts
		return "";
	}
	if (!P.IsInState('PlayerWalking') && !(Water != "" && P.IsInState('PlayerSwimming')))
	{
		// The last run left the player in the water: walk it out of the state,
		// so StartRun can put it at the next pose.
		if (Phase == 0 && P.IsInState('PlayerSwimming'))
		{
			P.GotoState('PlayerWalking');
			return StartRun(P);
		}
		// Died (a pit, lava) or otherwise left walking: the run is abandoned,
		// and a dead player is put back for the next one.
		if (Phase != 0)
			SkipRun("left PlayerWalking for "$P.GetStateName()$" at tick "$Tick);
		if (P.IsInState('Dying'))
			P.ServerReStartPlayer();
		return "";
	}
	if (K <= 0)
	{
		log("UTAREC NOK");
		P.ConsoleCommand("exit");
		return "";
	}
	if (Phase == 0)
		return StartRun(P);
	if (Phase == 1)
		return Settle(P, DeltaTime);
	return RunTick(P, DeltaTime);
}

// Phase 0: reads the next run, puts the player at its pose with its kit and
// its target, and starts it settling. Exits the game after the last run.
function string StartRun(UTARecPawn P)
{
	local Projectile Pr;
	local ShockWave Wave;

	if (Index >= ArrayCount(Runs) || Runs[Index] == "")
	{
		log("UTAREC DONE "$Index);
		P.ConsoleCommand("exit");
		Index = ArrayCount(Runs);
		return "";
	}
	if (!ParseRun(Runs[Index]))
	{
		SkipRun("unreadable");
		return "";
	}
	Phase = 1;
	Waited = 0;
	Still = 0;
	// What the last run left flying or spreading would reach this one
	// (UTA-0465: a Redeemer's shell, its ShockWave).
	foreach AllActors(class'Projectile', Pr)
		Pr.Destroy();
	foreach AllActors(class'ShockWave', Wave)
		Wave.Destroy();
	if (!P.SetLocation(Pose))
	{
		SkipRun("pose refused");
		return "";
	}
	P.Velocity = vect(0,0,0);
	P.Acceleration = vect(0,0,0);
	// The last run's blasts shook the view (PlayerPawn.ShakeView), which
	// moves the eye and so where this run's shots start (UTA-0465).
	ClearViewShake(P);
	// The eye only eases back from a shake, and Ready waits for it: put it
	// back now.
	P.EyeHeight = P.BaseEyeHeight;
	P.SetRotation(rot(0,1,0) * PoseYaw);
	P.ViewRotation = rot(0,1,0) * PoseYaw + rot(1,0,0) * AimPitch;
	if (Water == "wet")
	{
		// The move into the water set these by its ZoneChange, unless the last
		// run left the player in the same water: set them either way.
		P.SetPhysics(PHYS_Swimming);
		P.GotoState('PlayerSwimming');
	}
	else
		P.SetPhysics(PHYS_Falling); // it lands, then walks
	if (!Equip(P))
	{
		SkipRun("no weapon "$WeaponClass$" or "$SwitchClass);
		return "";
	}
	if (!PlaceTarget())
	{
		SkipRun("target refused");
		return "";
	}
	return "-";
}

// Phase 1: holds the aim until the player has been Ready for SettleSeconds,
// then begins the run; skips it after SkipSeconds.
function string Settle(UTARecPawn P, float DeltaTime)
{
	Waited += DeltaTime;
	P.ViewRotation = rot(0,1,0) * PoseYaw + rot(1,0,0) * AimPitch;
	if (Ready(P))
		Still += DeltaTime;
	else
		Still = 0;
	if (Still >= SettleSeconds)
	{
		// Whatever it drifted while settling: these start at rest at the pose.
		if (Water == "wet" || Water == "air" || Water == "moving")
		{
			P.SetLocation(Pose);
			P.Velocity = vect(0,0,0);
			P.Acceleration = vect(0,0,0);
		}
		Phase = 2;
		Tick = 0;
		TurnYaw = 0;
		TurnPitch = 0;
		LogBegin(P);
	}
	else if (Waited >= SkipSeconds)
		SkipRun("never settled");
	return "-";
}

// The run's BEGIN and PAWN lines.
function LogBegin(UTARecPawn P)
{
	if (WeaponClass == "")
		log("UTAREC 1 BEGIN run="$RunName$" map="$MapName$" rate="$Rate$" pose="$Pose.X$","$Pose.Y$","$Pose.Z$","$PoseYaw);
	else
		log("UTAREC 1 BEGIN run="$RunName$" map="$MapName$" rate="$Rate$" pose="$Pose.X$","$Pose.Y$","$Pose.Z$","$PoseYaw
			$" aim="$AimPitch$" weapon="$WeaponClass$" switch="$SwitchClass$" target="$TargetDist
			$" side="$TargetSide$" give="$GiveClass$" incoming="$IncomingClass);
	log("UTAREC 1 PAWN class="$P.Class.Name$" GroundSpeed="$P.GroundSpeed$" AirSpeed="$P.AirSpeed
		$" AccelRate="$P.AccelRate$" JumpZ="$P.JumpZ$" AirControl="$P.AirControl$" MaxStepHeight="$P.MaxStepHeight
		$" CollisionRadius="$P.CollisionRadius$" CollisionHeight="$P.CollisionHeight$" DodgeClickTime="$P.DodgeClickTime
		$" BaseEyeHeight="$P.BaseEyeHeight$" Mass="$P.Mass$" TimeDilation="$Level.TimeDilation
		$" ZoneGravityZ="$P.Region.Zone.ZoneGravity.Z$" ZoneGroundFriction="$P.Region.Zone.ZoneGroundFriction
		$" Bots="$BotCount()$" Handedness="$P.Handedness$" Health="$P.Health$PawnInWater(P));
}

// What a water run's PAWN line adds: the pawn's own swimming values, and its zone's.
function string PawnInWater(UTARecPawn P)
{
	local ZoneInfo Z;

	if (Water == "")
		return "";
	Z = P.Region.Zone;
	return " WaterSpeed="$P.WaterSpeed$" Buoyancy="$P.Buoyancy$" UnderWaterTime="$P.UnderWaterTime
		$" ZoneFluidFriction="$Z.ZoneFluidFriction$" ZoneTerminalVelocity="$Z.ZoneTerminalVelocity
		$" ZoneVelocityX="$Z.ZoneVelocity.X$" ZoneVelocityY="$Z.ZoneVelocity.Y$" ZoneVelocityZ="$Z.ZoneVelocity.Z;
}

// Phase 2: running. Tick 0 is the first tick after the player settled.
// Returns the keys the script holds now; ends the run at its end time.
function string RunTick(UTARecPawn P, float DeltaTime)
{
	local string Keys;

	if (Tick == 0)
	{
		StartTime = Level.TimeSeconds;
		if (!LaunchIncoming(P))
			return "-";
	}
	if (Level.TimeSeconds - StartTime >= EndTime)
	{
		log("UTAREC 1 END run="$RunName$" ticks="$Tick);
		Phase = 0;
		Index++;
		return "-";
	}
	bRowDue = true;
	Keys = KeysAt(Level.TimeSeconds - StartTime);
	// No mouse: the aim holds, but for the turn keys.
	if (InStr(Keys, "<") >= 0) TurnYaw -= TurnRate * DeltaTime;
	if (InStr(Keys, ">") >= 0) TurnYaw += TurnRate * DeltaTime;
	if (InStr(Keys, "^") >= 0) TurnPitch += TurnRate * DeltaTime;
	if (InStr(Keys, "_") >= 0) TurnPitch -= TurnRate * DeltaTime;
	P.ViewRotation = rot(0,1,0) * (PoseYaw + int(TurnYaw)) + rot(1,0,0) * ((AimPitch + int(TurnPitch)) & 65535);
	if (WeaponClass != "")
	{
		// No view shake: a blast's ShakeView rolls the view and moves the eye,
		// so where shots start, and our game has none (UTA-0465). PlayerTick's
		// ViewShake runs after this and finds nothing to do. The eye is left
		// to the game here: steps and landings move it, and the W row logs it.
		ClearViewShake(P);
		// ViewShake reads VertTimer only while ShakeTimer runs, and a new
		// shake (ClientShake) zeroes it first; cleared here all the same.
		P.VertTimer = 0;
	}
	return Keys;
}

// Stops a view shake: its time left, its roll and its push on the eye.
function ClearViewShake(UTARecPawn P)
{
	P.ShakeTimer = 0;
	P.ShakeMag = 0;
	P.ShakeVert = 0;
}

// The tick's row: this tick's input, and the state the last tick left.
function LogTick(UTARecPawn P, string Keys, float DeltaTime)
{
	local string BaseName;

	if (!bRowDue)
		return;
	bRowDue = false;
	LogWeapon(P);
	if (Water != "")
		log("UTAREC 1 S "$Tick$" "$P.GetStateName()$" "$P.Region.Zone.bWaterZone$" "$P.HeadRegion.Zone.bWaterZone
			$" "$P.FootRegion.Zone.bWaterZone$" "$P.PainTime$" "$P.ViewRotation.Pitch$" "$P.Health);
	if (P.Base == None)
		BaseName = "None";
	else
		BaseName = string(P.Base.Name);
	log("UTAREC 1 T "$Tick$" "$Level.TimeSeconds$" "$DeltaTime$" "$Keys$" "$P.aBaseY$" "$P.aStrafe
		$" "$Vec(P.Location)$" "$Vec(P.Velocity)$" "$Vec(P.Acceleration)
		$" "$PhysicsName(P.Physics)$" "$GetEnum(enum'EDodgeDir', P.DodgeDir)$" "$P.AnimSequence$" "$BaseName);
	Tick++;
}

// Calibration: no script; log the axes the player's real keys leave.
function LogCalibration(UTARecPawn P, float DeltaTime)
{
	if (!bStartsLogged)
	{
		bStartsLogged = true;
		StartTime = Level.TimeSeconds;
		log("UTAREC CAL READY");
	}
	if (P.IsInState('PlayerWaiting'))
		P.bReadyToPlay = true;
	log("UTAREC CAL "$DeltaTime$" "$P.aBaseY$" "$P.aStrafe);
	if (Level.TimeSeconds - StartTime > CalibrateSeconds)
	{
		log("UTAREC DONE");
		P.ConsoleCommand("exit");
	}
}

defaultproperties
{
	// Measured by ut-record --calibrate, 2026-11-10: 6000 on every held tick
	// at 30 and 120 fps (the aliases' Speed=300, scaled by the native input).
	K=6000
	CalibrateSeconds=12
	SettleSeconds=0.5
	SkipSeconds=5
}
