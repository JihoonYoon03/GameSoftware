#include "stdafx.h"
#include "Civic.h"
#include "Drawing.h"
#include "Overworld.h"
#include "ResidentAI.h"
#include "ResourceAssets.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <iostream>
#include "Monitoring/Monitor.h"

using namespace tutorial;
namespace
{
GameState &World()
{
    return Game::Get().GetState();
}
game::PlayerStats &Stats()
{
    return game::GameLevels::Mine().GetState().player;
}
void Exterior()
{
    Game::Get().Reset();
    auto &loadout = game::GameLevels::Mine().GetState().loadout;
    loadout.GrantPistol();
    loadout.Select(combat::WeaponSlot::Secondary);
    World().isInsideHome = false;
    World().residents.clear();
    World().playerPosition = World().cameraPosition = {2, 0};
}
void Aim(Vector2 target)
{
    World().cursorPosition = WorldCamera::ToViewport(
        Drawing::WorldToScreen(target.x, target.y, models::WorldScale::aimHeightPixels));
    World().cursorInsideViewport = true;
    World().mouseAiming = true;
    auto direction = game::MineLevel::GetAimDirection(game::GameLevels::AimAngle());
    World().facingYaw = std::atan2(direction.y, direction.x);
}
Resident Person(Vector2 position)
{
    Resident resident;
    resident.position = resident.home = resident.destination = position;
    resident.name = "검사 시민";
    return resident;
}
Vector2 Open(int city)
{
    auto center = Overworld::Cities()[city].center;
    for (int y = -25; y < 26; ++y)
    {
        for (int x = -25; x < 26; ++x)
        {
            Vector2 p = {center.x + x, center.y + y};
            if (!CivicJustice::Solid(p, 2) && !RoadNetwork::Get().Contains(p, 2) &&
                CityResidents::CanWalkSegment(World(), p, {p.x + 2, p.y}))
            {
                return p;
            }
        }
    }
    assert(false);
    return {};
}
void TestResponseScalingAndDispatch()
{
    Exterior();
    auto &law = CivicJustice::State();
    const auto incident = Open(0);
    law.wanted = 1;
    law.lastCrime = incident;
    law.sinceCrime = 1000;
    auto target = CivicJustice::DispatchTarget();
    assert(target && target->memorySeconds == ai::PerceptionSettings::kReportMemorySeconds);
    law.responseStarted = true;
    assert(!CivicJustice::DispatchTarget());
    SecurityOfficer observer;
    observer.id = 2;
    observer.position = incident;
    observer.lastKnown = {incident.x + 1, incident.y};
    observer.threat.Remember(ai::Stimulus::Report, 1.25f);
    law.officers = {observer};
    World().playerPosition = {incident.x + 150, incident.y + 150};
    target = CivicJustice::DispatchTarget();
    assert(target && Game::Distance(target->position, observer.lastKnown) < .001f &&
           target->memorySeconds == 1.25f);
    auto reinforcement = observer;
    reinforcement.id = 3;
    reinforcement.threat = {};
    reinforcement.threat.Remember(ai::Stimulus::Report, target->memorySeconds);
    law.officers.push_back(reinforcement);
    for (auto &o : law.officers)
    {
        o.threat.Advance(1.3f);
    }
    assert(!CivicJustice::DispatchTarget()); // Reinforcements cannot refresh an old report.
    law.sinceCrime = 7.75f;
    target = CivicJustice::DispatchTarget();
    assert(target && target->memorySeconds == .25f);
    law.sinceCrime = 8;
    assert(!CivicJustice::DispatchTarget());

    Exterior();
    law.wanted = 1;
    law.lastCrime = Open(0);
    law.sinceCrime = 0;
    World().playerPosition = World().cameraPosition = {law.lastCrime.x + 150, law.lastCrime.y + 150};
    for (int attempt = 0; attempt < 32 && law.officers.empty(); ++attempt)
    {
        law.spawnSeconds = 0;
        CivicJustice::Update(.01f);
    }
    assert(!law.officers.empty());
    const auto &dispatched = law.officers.front();
    const float dispatchDistance = Game::Distance(dispatched.position, law.lastCrime);
    assert(dispatchDistance >= 17.9f && dispatchDistance <= 34.1f &&
           Game::Distance(dispatched.lastKnown, law.lastCrime) < .001f &&
           Game::Distance(dispatched.position, World().playerPosition) > 100);
    law.sinceCrime = 100;
    law.officers.front().threat.Forget();
    const auto count = law.officers.size();
    law.spawnSeconds = 0;
    CivicJustice::Update(.01f);
    assert(!CivicJustice::DispatchTarget() && law.officers.size() == count);

    Exterior();
    World().playerPosition = World().cameraPosition = Open(0);
    const auto p = World().playerPosition;
    World().playerPosition.x += 2;
    law.wanted = 5;
    law.heat = 1000;
    law.identified = law.responseStarted = true;
    law.spawnSeconds = 1000;
    law.lastCrime = World().playerPosition;
    Stats().level = 21;
    SecurityOfficer shooter;
    shooter.id = 1;
    shooter.position = p;
    shooter.lastKnown = World().playerPosition;
    shooter.tier = shooter.weaponTier = 5;
    shooter.health = 50;
    shooter.weapon = combat::SecurityCarbine(5, 77);
    law.officers = {shooter};
    CivicJustice::Update(.01f);
    assert(!law.bullets.empty());
    const int damage = law.bullets.back().damage;
    assert(damage == SecurityResponse::ForTier(5, 21).damage);
    law.bullets.clear();
    law.officers.front().weapon.Reset();
    Stats().defense = 500;
    Stats().maxHealth = 100000;
    CivicJustice::Update(.01f);
    assert(!law.bullets.empty() && law.bullets.back().damage == damage && law.officers.front().health == 50);
    const auto snapshot = monitoring::WorldSnapshot::Build(1, "response-test");
    assert(snapshot.find("\"damage_before_defense\":60") != std::string::npos &&
           snapshot.find("\"dispatch_target\":") != std::string::npos);
    law.wanted = 1;
    law.heat = 20;
    law.officers.resize(3, shooter);
    for (size_t i = 0; i < law.officers.size(); ++i)
    {
        auto &o = law.officers[i];
        o.id = i + 1;
        o.position.y = p.y + float(i) * .6f;
        o.threat.Remember(ai::Stimulus::Report, 4);
    }
    CivicJustice::Update(.01f);
    assert(law.officers[0].tier == 1 && law.officers[0].health == 50);
    assert(law.officers[2].departing && !law.officers[2].threat.Known());
    law.wanted = 3;
    law.heat = 400;
    CivicJustice::Update(.01f);
    assert(law.officers[0].health == 50); // Escalation never heals existing responders.
    Game::Get().Reset();
}
void TestSeverityAndMemory()
{
    Exterior();
    auto &law = CivicJustice::State();
    for (auto offense : {Offense::Discharge, Offense::VehicleDamage, Offense::RecklessDriving})
    {
        CivicJustice::Report(offense, World().playerPosition);
    }
    assert(law.heat == 0 && law.wanted == 0 && law.infamy == 0 && law.pendingInfamy == 0);
    CivicJustice::Report(Offense::Assault, World().playerPosition);
    assert(law.wanted == 1 && law.infamy == 0 && law.pendingInfamy > 0);
    for (int i = 0; i < 30; ++i)
    {
        CivicJustice::Report(Offense::OfficerKilled, World().playerPosition);
    }
    assert(law.wanted == 1 && law.heat == 1000 && law.infamy == 0);
    // Both elapsed case time and a new qualified offense are required for each escalation.
    for (float gate : {25.f, 60.f, 105.f, 165.f})
    {
        int previous = law.wanted;
        World().isInsideHome = true;
        CivicJustice::Update(gate - law.pursuitSeconds - .1f);
        CivicJustice::Report(Offense::Assault, World().playerPosition);
        assert(law.wanted == previous);
        CivicJustice::Update(.11f);
        assert(law.wanted == previous); // Waiting alone never adds another star.
        CivicJustice::Report(Offense::Assault, World().playerPosition);
        assert(law.wanted == previous + 1);
    }
    World().isInsideHome = false;
    SecurityOfficer witness;
    witness.position = {World().playerPosition.x - 1, World().playerPosition.y};
    witness.facing.yaw = 0;
    witness.lastKnown = World().playerPosition;
    law.officers.push_back(witness);
    CivicJustice::Update(.01f);
    assert(law.wanted == 5 && law.identified && law.infamy == 100 && law.pendingInfamy == 0);
    assert(CivicJustice::ShopPrice(100) == 175 && CivicJustice::ShopPrice(-10) == 0);
    World().isInsideHome = true;
    CivicJustice::Update(150);
    assert(law.wanted == 0 && law.infamy > 99 && CivicJustice::ShopPrice(100) > 100);
    World().isInsideHome = false;
    World().playerPosition = Open(3);
    auto resident = Person({World().playerPosition.x + .8f, World().playerPosition.y});
    resident.cityIndex = 3;
    World().residents = {resident};
    float before = Game::Distance(resident.position, World().playerPosition);
    CityResidents::Get().Update(World(), .05f);
    assert(World().residents[0].activity == ResidentActivity::Fleeing);
    assert(Game::Distance(World().residents[0].position, World().playerPosition) > before);
}
void TestFireMeleeAndWalls()
{
    Exterior();
    World().residents = {Person({5, 0})};
    Aim({5, 0});
    auto &pistol = game::GameLevels::Mine().GetState().pistol;
    int rounds = pistol.GetRounds();
    CivicCombat::Fire();
    assert(pistol.GetRounds() == rounds - 1);
    CivicCombat::Update(.15f);
    assert(World().residents[0].health < 100 && CivicJustice::State().wanted >= 1);
    World().playerPosition = {4, 0};
    CivicJustice::State().bullets.clear();
    CivicCombat::Melee();
    int health = World().residents[0].health;
    assert(health <= 70);
    CivicCombat::Melee();
    assert(World().residents[0].health == health);
    CivicCombat::DamageResident(0, 999, {3, 0}, true);
    assert(World().residents[0].health == 0);
    auto heat = CivicJustice::State().heat;
    assert(!CivicCombat::DamageResident(0, 999, {3, 0}, true) && CivicJustice::State().heat == heat);
    Exterior();
    bool tested = false;
    for (const auto &building : World().buildings)
    {
        Vector2 a = {building.x - 1, building.y + building.depth * .5f};
        Vector2 b = {building.x + building.width + 1, a.y};
        if (CivicJustice::Solid(a, .4f) || CivicJustice::Solid(b, .4f))
        {
            continue;
        }
        assert(!CivicJustice::ClearLine(a, b));
        World().playerPosition = a;
        World().residents = {Person(b)};
        Aim(b);
        CivicCombat::Fire();
        CivicCombat::Update(.5f);
        assert(World().residents[0].health == 100 && CivicJustice::State().bullets.empty());
        tested = true;
        break;
    }
    assert(tested);
    // Story actors are seriously injured rather than permanently deleting the story's only contact.
    assert(CivicCombat::DamageLandmark(0, 999) && CivicCombat::LandmarkDown(kLiaPosition));
    World().isInsideHome = true;
    CivicJustice::Update(61);
    assert(!CivicCombat::LandmarkDown(kLiaPosition));
}
void TestBodiesAndVehicles()
{
    Exterior();
    World().playerPosition = {2, 0};
    World().residents = {Person({3, 0})};
    auto resolved = BodyCollision::MovePlayer({2, 0}, {8, 0});
    assert(resolved.x < 3 && Game::Distance(resolved, World().residents[0].position) >= .35f);
    auto &traffic = Overworld::Traffic();
    for (int i = 0; i < 180; ++i)
    {
        traffic.Update(World(), 1.f / 60);
    }
    assert(!traffic.Vehicles().empty());
    auto id = traffic.Vehicles().front().id;
    auto location = traffic.Vehicles().front().position;
    assert(traffic.DamageVehicle(id, 999));
    auto find = [&]() -> const TrafficVehicle & {
        return *std::find_if(traffic.Vehicles().begin(), traffic.Vehicles().end(),
                             [=](const TrafficVehicle &c) { return c.id == id; });
    };
    assert(find().health == 0 && find().speed == 0 && find().reservedFrom == -1 && !find().occupied);
    traffic.Update(World(), .5f);
    assert(Game::Distance(location, find().position) < .001f);
    auto heat = CivicJustice::State().heat;
    assert(!traffic.DamageVehicle(id, 30) && CivicJustice::State().heat == heat);
    // Existing moving traffic, not a mocked damage event, must strike a pedestrian on its swept hull.
    auto moving =
        std::find_if(traffic.Vehicles().begin(), traffic.Vehicles().end(), [&](const TrafficVehicle &c) {
            return c.health > 0 && c.speed > 1 &&
                   traffic.RenderElevation(size_t(&c - traffic.Vehicles().data())) < .1f;
        });
    assert(moving != traffic.Vehicles().end());
    World().playerPosition = moving->position;
    Stats().health = Stats().maxHealth;
    BodyCollision::VehicleContacts(.03f);
    assert(Stats().health < Stats().maxHealth);
    // A second contact in the same impact window cannot drain health once per simulation substep.
    int health = Stats().health;
    BodyCollision::VehicleContacts(.03f);
    assert(Stats().health == health);
    CivicJustice::State().playerImpact = {};
    Stats().health = 1;
    for (int i = 0; i < 120; ++i)
    {
        traffic.Update(World(), 1.f / 60);
    }
    moving = std::find_if(traffic.Vehicles().begin(), traffic.Vehicles().end(), [&](const TrafficVehicle &c) {
        return c.health > 0 && c.speed > 1 &&
               traffic.RenderElevation(size_t(&c - traffic.Vehicles().data())) < .1f;
    });
    assert(moving != traffic.Vehicles().end());
    World().playerPosition = moving->position;
    BodyCollision::VehicleContacts(.03f);
    assert(HospitalRecovery::Active() && Stats().health == 0);
}
void TestVehicleWreckLifecycle()
{
    Exterior();
    auto &world = World();
    auto &traffic = Overworld::Traffic();
    auto &cars = const_cast<std::vector<TrafficVehicle> &>(traffic.Vehicles());
    TrafficVehicle wreck;
    wreck.id = 900000;
    wreck.health = 0;
    wreck.position = world.playerPosition;
    wreck.wreckSeconds = VehicleWreck::FadeStartSeconds;
    cars.push_back(wreck);
    auto contains = [&] {
        return std::any_of(cars.begin(), cars.end(), [&](const auto &car) { return car.id == wreck.id; });
    };
    traffic.Update(world, .05f);
    assert(contains()); // A visible wreck remains during its fade.
    for (int i = 0; i < 65; ++i)
    {
        traffic.Update(world, .05f);
    }
    assert(!contains());

    AirTraffic trafficInAir;
    auto &aircraft = const_cast<std::vector<AircraftActor> &>(trafficInAir.Aircraft());
    AircraftActor falling;
    falling.id = 900001;
    falling.health = 0;
    falling.position = world.playerPosition;
    falling.altitude = 2;
    falling.wreckSeconds = VehicleWreck::RetireSeconds;
    aircraft.push_back(falling);
    trafficInAir.Update(world, .05f);
    assert(aircraft.front().id == falling.id && aircraft.front().altitude < 2 &&
           aircraft.front().altitude > .2f && aircraft.front().fallSpeed > 0);
    for (int i = 0; i < 30; ++i)
    {
        trafficInAir.Update(world, .05f);
    }
    assert(std::none_of(aircraft.begin(), aircraft.end(),
                        [&](const auto &craft) { return craft.id == falling.id; }));
}
void TestNavigationProgress()
{
    Exterior();
    const auto center = Open(0);
    World().playerPosition = World().cameraPosition = {center.x + 20, center.y + 20};
    for (int i = 0; i < 2; ++i)
    {
        const float sign = i ? 1.f : -1.f;
        auto resident = Person({center.x + sign, center.y});
        resident.destination = {center.x - sign, center.y};
        resident.route = {{resident.destination, -1}};
        World().residents.push_back(resident);
    }
    bool arrived = false;
    for (int frame = 0; frame < 240 && !arrived; ++frame)
    {
        CityResidents::Get().Update(World(), 1.f / 30);
        const auto &a = World().residents[0], &b = World().residents[1];
        assert(Game::Distance(a.position, b.position) >= .35f);
        assert(!RoadNetwork::Get().Contains(a.position, .2f) &&
               !RoadNetwork::Get().Contains(b.position, .2f));
        arrived = Game::Distance(a.position, {center.x + 1, center.y}) <= .08f &&
                  Game::Distance(b.position, {center.x - 1, center.y}) <= .08f;
    }
    assert(arrived); // Opposing pedestrians must pass, rather than abandon the same blocked edge.

    World().residents.clear();
    World().playerPosition = {center.x + 10, center.y};
    auto &law = CivicJustice::State();
    law.wanted = 1;
    law.heat = 20;
    law.identified = true;
    law.spawnSeconds = law.playerGrace = 100;
    SecurityOfficer officer;
    officer.id = 1;
    officer.position = center;
    officer.lastKnown = {center.x + 2, center.y};
    officer.facing.yaw = kPi;
    officer.route = {{center.x + 1, center.y}, officer.lastKnown};
    law.officers = {officer};
    CivicJustice::Update(.05f);
    assert(law.officers.front().route.size() == 2 && law.officers.front().navigationSeconds < 0);
    assert(Game::Distance(law.officers.front().position, center) > .01f);
}
void TestPolice()
{
    Exterior();
    World().playerPosition = World().cameraPosition = Open(1);
    auto &law = CivicJustice::State();
    law.playerGrace = 10000;
    law.wanted = 5;
    law.heat = 1000;
    law.identified = true;
    law.infamy = 80;
    law.sinceCrime = 0;
    law.lastCrime = World().playerPosition;
    size_t seen = 0;
    auto started = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i)
    {
        CivicJustice::Update(.05f);
        BodyCollision::Update(.05f);
        if (law.officers.size() > seen)
        {
            const auto &officer = law.officers.back();
            assert(officer.tier == 5 && officer.health >= 260);
            assert(TrafficSystem::OutsideView(officer.position, World().cameraPosition, 85));
            seen = law.officers.size();
        }
        assert(law.officers.size() <= 16);
        for (const auto &officer : law.officers)
        {
            assert(!CivicJustice::Solid(officer.position, .28f));
        }
    }
    assert(seen >= 6);
    std::cout
        << "Security simulation: "
        << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() /
               1000
        << " ms/update\n";
    law.officers.clear();
    law.bullets.clear();
    SecurityOfficer officer;
    officer.position = {World().playerPosition.x + 3, World().playerPosition.y};
    officer.lastKnown = World().playerPosition;
    officer.tier = 1;
    officer.health = 100;
    officer.facing.yaw = 3.14159265f;
    law.officers.push_back(officer);
    law.playerGrace = 0;
    law.playerImpact = {};
    law.spawnSeconds = 100;
    Stats().health = Stats().maxHealth;
    CivicJustice::Update(.05f);
    assert(Stats().health == Stats().maxHealth && law.bullets.size() == 1);
    const auto shot = law.bullets.front();
    assert(!shot.playerOwned && std::fabs(shot.direction.y) > .001f);
    CivicCombat::Update(.15f); // Damage occurs along the deviated projectile path, never at trigger time.
    assert(Stats().health < Stats().maxHealth);
    int health = Stats().health;
    CivicJustice::Update(.05f);
    assert(Stats().health == health);
    auto infamy = law.infamy;
    assert(CivicCombat::DamageOfficer(0, 999, {1, 0}));
    assert(law.infamy >= infamy);
}
void TestHighSpeedOverlapRecovery()
{
    auto block = [](Vector2 p) { return std::fabs(p.x) < 1.1f && std::fabs(p.y) < 2.5f; };
    auto freed = BodyCollision::Slide({0, 0}, {0, 0}, block);
    assert(!block(freed) && Game::Distance({0, 0}, freed) < 1.3f);
    auto wall = [](Vector2 p) { return p.x > 0 && p.x < .025f; };
    auto stopped = BodyCollision::Slide({-4, 0}, {4, 1}, wall);
    assert(stopped.x <= 0 && stopped.y > .8f); // Sweep a thin obstacle, even for a large displacement.
    for (int orientation = 0; orientation < 3; ++orientation)
    {
        Exterior();
        auto center = Open(0);
        World().playerPosition = World().cameraPosition = center;
        auto &traffic = Overworld::Traffic();
        for (int i = 0; i < 120; ++i)
        {
            traffic.Update(World(), 1.f / 60);
        }
        auto found =
            std::find_if(traffic.Vehicles().begin(), traffic.Vehicles().end(), [&](const TrafficVehicle &c) {
                return traffic.RenderElevation(size_t(&c - traffic.Vehicles().data())) < .1f;
            });
        assert(found != traffic.Vehicles().end());
        auto car = *found;
        // Keep production mesh/ground lane data, but control the collision pose and velocity.
        auto &cars = const_cast<std::vector<TrafficVehicle> &>(traffic.Vehicles());
        cars.assign(1, car);
        cars[0].position = center;
        cars[0].previousPosition = {center.x - 4, center.y};
        cars[0].yaw = cars[0].previousYaw = orientation * tutorial::kPi / 4;
        cars[0].speed = 12;
        World().residents.clear();
        auto separated = BodyCollision::MovePlayer(center, center);
        assert(Game::Distance(center, separated) > .5f && !CivicJustice::Solid(separated, .18f));
        auto &w = World();
        w.isBikeMounted = true;
        w.bikeYaw = cars[0].yaw + .7f;
        w.bikeElevation = 0;
        w.bikeSafePoseValid = false;
        bool parked = false;
        for (int ring = 1; ring <= 12 && !parked; ++ring)
        {
            for (int i = 0; i < 32; ++i)
            {
                float a = i * tutorial::kPi / 16;
                Vector2 p = {center.x + std::cos(a) * ring * .25f, center.y + std::sin(a) * ring * .25f};
                if (!BodyCollision::BikeBlocked(p, w.bikeYaw, 0))
                {
                    w.playerPosition = w.bikePosition = p;
                    BodyCollision::RecoverBike();
                    parked = true;
                    break;
                }
            }
        }
        assert(parked && w.bikeSafePoseValid);
        // Fast contact first embeds and rotates the chassis; the post-contact pass must validate
        // its entire footprint, restore an unoccupied pose and still allow the next escape input.
        w.playerPosition = w.bikePosition = center;
        w.bikeYaw += .6f;
        w.bikeSpeed = Overworld::kBikeBoostSpeed;
        CivicJustice::State().playerImpact.invulnerability = 1000;
        assert(BodyCollision::BikeBlocked(w.bikePosition, w.bikeYaw, 0));
        BodyCollision::VehicleContacts(.05f);
        assert(!BodyCollision::BikeBlocked(w.bikePosition, w.bikeYaw, w.bikeElevation));
        assert(Game::Distance(w.playerPosition, w.bikePosition) < .001f);
        // With no history (for example, a moving car reaches a newly mounted bike), radial
        // recovery must also escape a full vehicle-width overlap rather than remain pinned.
        w.bikeSafePoseValid = false;
        w.playerPosition = w.bikePosition = center;
        BodyCollision::RecoverBike();
        assert(!BodyCollision::BikeBlocked(w.bikePosition, w.bikeYaw, w.bikeElevation));
        w.pressedKeys['s'] = true;
        auto before = w.playerPosition;
        for (int i = 0; i < 30; ++i)
        {
            Overworld::UpdateBike(w, 1.f / 60);
        }
        if (Game::Distance(before, w.playerPosition) < .1f)
        {
            w.pressedKeys['s'] = false;
            w.pressedKeys['w'] = true;
            for (int i = 0; i < 30; ++i)
            {
                Overworld::UpdateBike(w, 1.f / 60);
            }
        }
        assert(Game::Distance(before, w.playerPosition) > .1f);
    }
    Game::Get().Reset();
}
void TestSecuritySpreadAndEvasion()
{
    combat::SecurityCarbine carbine(1, 4253), elite(5, 4254);
    assert(carbine.GetSpread() > elite.GetSpread());
    float initial = carbine.GetSpread();
    combat::Shot shot;
    int misses = 0;
    for (int i = 0; i < carbine.GetMagazineSize(); ++i)
    {
        assert(carbine.TryFire(0, shot));
        if (std::fabs(std::sin(shot.angle)) * 8 > .18f)
        {
            ++misses;
        }
        assert(std::fabs(shot.angle) <= .28f);
        carbine.Update(1.41f);
    }
    assert(misses > 0 && carbine.GetSpread() > initial && carbine.GetRounds() == 0);
    assert(!carbine.TryFire(0, shot) && carbine.IsReloading());
    carbine.Update(2.2f);
    assert(!carbine.IsReloading() && carbine.GetRounds() == carbine.GetMagazineSize());
    carbine.Update(60);
    assert(std::fabs(carbine.GetSpread() - initial) < .0001f);
    Exterior();
    auto &law = CivicJustice::State();
    auto point = Open(0);
    World().playerPosition = point;
    law.playerGrace = 0;
    law.playerImpact = {};
    const int health = Stats().health;
    law.bullets.push_back({{point.x - 1, point.y}, {1, 0}, 32, 20, 100, false});
    World().playerPosition.y += 1;
    CivicCombat::Update(.1f);
    assert(Stats().health == health); // Moving off the path evades an already fired shot.
    assert(!law.bullets.empty() && std::fabs(law.bullets.front().position.y - point.y) < .001f);
    law.bullets.clear();
    // Hostile bullets use the same swept wall obstruction as player bullets.
    World().buildings = {{point.x + 1, point.y - 1, 2, 2, 100}};
    law.bullets.push_back({point, {1, 0}, 32, 20, 100, false});
    CivicCombat::Update(.2f);
    assert(law.bullets.empty() && Stats().health == health);
}
void TestMountedImpactControls()
{
    Exterior();
    auto &g = Game::Get();
    auto &w = World();
    auto &impact = CivicJustice::State().playerImpact;
    const auto center = Open(0);
    w.playerPosition = w.cameraPosition = center;
    auto &traffic = Overworld::Traffic();
    for (int i = 0; i < 120; ++i)
    {
        traffic.Update(w, 1.f / 60);
    }
    auto found =
        std::find_if(traffic.Vehicles().begin(), traffic.Vehicles().end(), [&](const TrafficVehicle &c) {
            return traffic.RenderElevation(size_t(&c - traffic.Vehicles().data())) < .1f;
        });
    assert(found != traffic.Vehicles().end());
    auto car = *found;
    auto &cars = const_cast<std::vector<TrafficVehicle> &>(traffic.Vehicles());
    cars.assign(1, car);
    cars[0].position = cars[0].previousPosition = center;
    cars[0].speed = Overworld::kBikeBoostSpeed;
    w.isBikeMounted = true;
    w.bikePosition = center;
    w.bikeSpeed = Overworld::kBikeBoostSpeed;
    w.bikeSafePoseValid = false;
    CivicJustice::State().playerGrace = 0;
    impact = {};
    BodyCollision::VehicleContacts(1.f / 60);
    assert(w.isBikeMounted && Stats().health > 0 && Stats().health < Stats().maxHealth);
    assert(impact.response == BodyResponse::Knockdown && impact.seconds > 0);

    // Isolate the rider reaction from geometric separation, then run the actual game update
    // (not UpdateBike directly). The former check skipped this input gate and disabled damage.
    cars.clear();
    w.playerPosition = w.bikePosition = center;
    w.bikeYaw = 0;
    w.StopMotion();
    w.bikeSafePoseValid = false;
    float seconds = impact.seconds;
    g.KeyDown('d', 0, 0);
    g.Update(1.f / 60);
    g.KeyUp('d', 0, 0);
    // Angular acceleration still responds immediately, without an instant full-rate turn.
    assert(w.bikeYaw > .001f && w.bikeYaw < .01f && w.bikeYawSpeed > .1f);
    assert(impact.seconds < seconds && impact.seconds > 0);
    assert(Game::Distance(w.playerPosition, w.bikePosition) < .001f);
    g.KeyDown('s', 0, 0);
    auto before = w.playerPosition;
    for (int i = 0; i < 10; ++i)
    {
        g.Update(1.f / 60);
    }
    assert(w.bikeSpeed < 0 && Game::Distance(before, w.playerPosition) > .01f);
    for (int i = 0; i < 40; ++i)
    {
        g.Update(1.f / 60);
    }
    assert(impact.seconds == 0 && impact.response == BodyResponse::None);
    assert(Game::Distance(w.playerPosition, w.bikePosition) < .001f);
    g.KeyUp('s', 0, 0);
    g.KeyDown('w', 0, 0);
    for (int i = 0; i < 10; ++i)
    {
        g.Update(1.f / 60);
    }
    assert(w.bikeSpeed > 0);
    g.KeyUp('w', 0, 0);
    for (int i = 0; i < 30; ++i)
    {
        g.Update(1.f / 60);
    }
    Overworld::ToggleBike(w);
    assert(!w.isBikeMounted);
    before = w.playerPosition;
    g.KeyDown('w', 0, 0);
    for (int i = 0; i < 5; ++i)
    {
        g.Update(1.f / 60);
    }
    assert(Game::Distance(before, w.playerPosition) > .01f);
    g.KeyUp('w', 0, 0);
    // Pedestrians still experience the existing short knockdown and displacement.
    CivicJustice::State().playerGrace = 0;
    impact = {};
    CivicCombat::DamagePlayer(5, {4, 0});
    assert(impact.response == BodyResponse::Knockdown);
    g.KeyDown('w', 0, 0);
    g.Update(1.f / 60);
    assert(w.movementAmount == 0 && impact.seconds > 0);
    for (int i = 0; i < 42; ++i)
    {
        g.Update(1.f / 60);
    }
    assert(impact.response == BodyResponse::None && w.movementAmount > 0);
    g.KeyUp('w', 0, 0);
    g.Reset();
}
void TestUnidentifiedEscapeAndVision()
{
    Exterior();
    auto &law = CivicJustice::State();
    World().playerPosition = World().cameraPosition = Open(0);
    law.infamy = 35;
    CivicJustice::Report(Offense::Assault, World().playerPosition);
    law.spawnSeconds = 1000;
    CivicJustice::Update(30);
    assert(law.wanted == 1 && !law.responseStarted && law.initialUnseenSeconds == 0 && law.infamy == 35);
    SecurityOfficer officer;
    officer.position = World().playerPosition;
    officer.position.x -= 1;
    officer.lastKnown = officer.position;
    officer.facing.yaw = 3.14159265f;
    officer.navigationSeconds = 1000;
    assert(!CivicJustice::CanSee(officer, World().playerPosition));
    law.officers.push_back(officer);
    CivicJustice::Update(.01f);
    assert(law.responseStarted && !law.identified && law.initialUnseenSeconds == 0);
    CivicJustice::Report(Offense::Assault, World().playerPosition);
    assert(law.responseStarted && law.initialUnseenSeconds == 0);
    // Stay indoors while responders search the last reported location. Only simulation time counts.
    World().isInsideHome = true;
    CivicJustice::Update(19.9f);
    assert(law.wanted == 1 && law.infamy == 35 && law.pendingInfamy > 0);
    CivicJustice::Report(Offense::Assault, World().playerPosition);
    assert(law.initialUnseenSeconds == 19.9f); // Another crime does not restart the first-response clock.
    CivicJustice::Update(.11f);
    assert(law.wanted == 0 && law.heat == 0 && law.infamy == 35 && law.pendingInfamy == 0);
    Exterior();
    World().playerPosition = Open(0);
    CivicJustice::Report(Offense::Assault, World().playerPosition);
    officer.position = {World().playerPosition.x - 1, World().playerPosition.y};
    officer.lastKnown = World().playerPosition;
    officer.facing.yaw = 0;
    assert(CivicJustice::CanSee(officer, World().playerPosition));
    assert(!CivicJustice::CanSee(officer, {officer.position.x, officer.position.y + 2}));
    assert(!CivicJustice::CanSee(officer, {officer.position.x + 27, officer.position.y}));
    assert(!CivicJustice::CanSee(officer, World().playerPosition, 1));
    law.officers.push_back(officer);
    CivicJustice::Update(.01f);
    assert(law.identified && law.infamy > 0 && law.pendingInfamy == 0);
    float established = law.infamy;
    World().isInsideHome = true;
    law.wanted = 5;
    law.heat = 1000;
    CivicJustice::Update(19.9f);
    assert(law.wanted == 5 && law.heat == 1000 && law.infamy == established);
    // Being seen again restarts the continuous twenty-second escape window.
    World().isInsideHome = false;
    law.officers.front().facing.yaw = 0;
    law.officers.front().route.clear();
    CivicJustice::Update(.01f);
    assert(law.unseenSeconds == 0 && law.wanted == 5);
    World().isInsideHome = true;
    CivicJustice::Update(19.9f);
    assert(law.wanted == 5 && law.heat == 1000);
    CivicJustice::Report(Offense::Assault, World().playerPosition);
    established = law.infamy;
    CivicJustice::Update(.1f);
    assert(law.wanted == 5 && law.heat == 1000); // A new qualifying crime also restarts the window.
    CivicJustice::Update(19.9f);
    assert(law.wanted == 0 && law.heat == 0 && law.infamy == established);
    // Lower levels also clear in one step, with no gradual heat decay beforehand.
    for (int level = 1; level < 5; ++level)
    {
        law.wanted = level;
        law.heat = level * 180.f;
        law.identified = law.responseStarted = true;
        law.sinceCrime = law.unseenSeconds = 0;
        CivicJustice::Update(19.9f);
        assert(law.wanted == level && law.heat == level * 180.f);
        CivicJustice::Update(.1f);
        assert(law.wanted == 0 && law.heat == 0 && law.infamy == established);
    }
    // A wall blocks the same rays used by the minimap cone and by detection.
    Exterior();
    auto p = Open(0);
    World().buildings = {{p.x + 1, p.y - 1, 2, 2, 100}};
    CivicJustice::Reset(World());
    officer.position = p;
    officer.facing.yaw = 0;
    assert(!CivicJustice::CanSee(officer, {p.x + 4, p.y}));
    assert(CivicJustice::SightDistance(officer, 0) < 4);
}
void TestQualifyingDamageAndAircraft()
{
    Exterior();
    auto &law = CivicJustice::State();
    Aim({World().playerPosition.x + 3, World().playerPosition.y});
    CivicCombat::Fire();
    CivicCombat::Update(.05f);
    assert(law.heat == 0 && law.pendingInfamy == 0);
    auto &traffic = Overworld::Traffic();
    for (int i = 0; i < 240; ++i)
    {
        traffic.Update(World(), 1.f / 60);
    }
    assert(traffic.Vehicles().size() > 1);
    auto id = traffic.Vehicles()[0].id;
    assert(traffic.DamageVehicle(id, 1) && law.heat == 0);
    assert(traffic.DamageVehicle(id, 999) && law.wanted == 1 && law.pendingInfamy > 0);
    float heat = law.heat;
    assert(!traffic.DamageVehicle(id, 999) && law.heat == heat);
    auto &empty = const_cast<TrafficVehicle &>(traffic.Vehicles()[1]);
    empty.occupied = false;
    assert(traffic.DamageVehicle(empty.id, 999) && law.heat == heat);
    World().residents = {Person({2, 0})};
    assert(CivicCombat::DamageResident(0, 10, {1, 0}, false) && law.heat == heat);
    assert(CivicCombat::DamageLandmark(0, 1, false) && law.heat == heat);
    Exterior();
    auto &air = Overworld::Flights();
    for (int i = 0; i < 240; ++i)
    {
        air.Update(World(), .05f);
    }
    assert(air.Aircraft().size() > 1);
    auto first = air.Aircraft()[0].id;
    assert(air.DamageAircraft(first, 1) && law.heat == 0);
    assert(air.DamageAircraft(first, 999) && law.wanted == 1);
    heat = law.heat;
    assert(!air.DamageAircraft(first, 999) && law.heat == heat);
    auto &unmanned = const_cast<AircraftActor &>(air.Aircraft()[1]);
    unmanned.occupied = false;
    assert(air.DamageAircraft(unmanned.id, 999) && law.heat == heat);
    // Real weapon input selects a visible aircraft's elevation and uses a travelling 3D projectile.
    Exterior();
    for (int i = 0; i < 200; ++i)
    {
        Overworld::Flights().Update(World(), .05f);
    }
    bool hit = false;
    for (const auto &craft : Overworld::Flights().Aircraft())
    {
        const auto &mesh = models::ResourceAssets::Get(
            models::ModelLibrary::Aircraft(craft.type, craft.alternate).resourceId);
        models::Transform3D transform;
        transform.yaw = craft.yaw;
        transform.roll = craft.bank;
        transform.position.z = craft.altitude;
        auto center =
            transform.Apply({(mesh.minimum.x + mesh.maximum.x) * .5f, (mesh.minimum.y + mesh.maximum.y) * .5f,
                             (mesh.minimum.z + mesh.maximum.z) * .5f});
        for (Vector2 offset : {Vector2{-8, 0}, {8, 0}, {0, -8}, {0, 8}})
        {
            Vector2 origin = {craft.position.x + offset.x, craft.position.y + offset.y};
            if (CivicJustice::Solid(origin, .3f) || !CivicJustice::ClearLine(origin, craft.position))
            {
                continue;
            }
            World().playerPosition = World().cameraPosition = origin;
            World().cursorPosition = WorldCamera::ToViewport(Drawing::WorldToScreen(
                craft.position.x + center.x, craft.position.y + center.y, center.z * 44));
            World().mouseAiming = true;
            game::GameLevels::Mine().GetState().pistol.Reset();
            law.airBullets.clear();
            law.bullets.clear();
            int before = craft.health;
            CivicCombat::Fire();
            if (law.airBullets.empty())
            {
                continue;
            }
            assert(craft.health == before);
            CivicCombat::Update(.7f);
            if (craft.health < before)
            {
                hit = true;
                assert(law.heat == 0);
                break;
            }
        }
        if (hit)
        {
            break;
        }
    }
    assert(hit);
}
void TestPerceptionAndRememberedPositions()
{
    Exterior();
    auto &world = World();
    auto point = Open(0);
    world.residents = {Person(point)};
    auto &resident = world.residents.front();
    resident.lastThreat = {point.x - 4, point.y};
    resident.threat.Remember(ai::Stimulus::Report, 8);
    world.playerPosition = {point.x + 4, point.y};
    CityResidents::Get().Update(world, .05f);
    assert(resident.decision == ai::Decision::Withdraw && resident.position.x > point.x);
    assert(resident.lastThreat.x == point.x - 4); // Flee the event, not the hidden live player.
    resident.position = point;
    resident.profession = ResidentProfession::Guard;
    resident.lastThreat = {point.x + 4, point.y};
    resident.threat = {};
    resident.threat.Observe(true, 4);
    resident.perceptionCooldown = 1;
    CityResidents::Get().Update(world, .05f);
    assert(resident.decision == ai::Decision::Observe && Game::Distance(point, resident.position) < .001f);

    Exterior();
    auto &law = CivicJustice::State();
    point = Open(0);
    world.playerPosition = {point.x - 100, point.y - 100};
    law.wanted = 1;
    law.heat = 20;
    law.spawnSeconds = 1000;
    SecurityOfficer officer;
    officer.id = 1;
    officer.position = point;
    officer.lastKnown = {point.x + 1, point.y};
    officer.route = {officer.lastKnown};
    officer.navigationSeconds = 10;
    officer.threat.Remember(ai::Stimulus::Report, 8);
    law.officers = {officer};
    CivicJustice::Update(.05f);
    assert(law.officers.front().decision == ai::Decision::Investigate);
    assert(Game::Distance(law.officers.front().lastKnown, officer.lastKnown) < .001f);
    law.officers.front().threat.Advance(9);
    const auto stopped = law.officers.front().position;
    CivicJustice::Update(.05f);
    assert(law.officers.front().decision == ai::Decision::Routine &&
           Game::Distance(stopped, law.officers.front().position) < .001f);
}
void TestCooperativeShotHold()
{
    Exterior();
    auto &world = World();
    auto &law = CivicJustice::State();
    const auto p = Open(0);
    world.playerPosition = {p.x + 2, p.y};
    law.wanted = 1;
    law.heat = 20;
    law.spawnSeconds = 1000;
    SecurityOfficer shooter, ally;
    shooter.id = 1;
    shooter.position = p;
    shooter.facing.yaw = 0;
    ally.id = 2;
    ally.position = {p.x + 1, p.y};
    ally.facing.yaw = kPi;
    law.officers = {shooter, ally};
    assert(CivicJustice::FriendlyFireBlocked(law.officers[0], world.playerPosition));
    const int rounds = law.officers[0].weapon.GetRounds();
    CivicJustice::Update(.05f);
    assert(law.officers[0].teamwork.task == ai::TeamTask::HoldFire &&
           law.officers[0].weapon.GetRounds() == rounds);
    law.officers[1].position.y += 2;
    assert(!CivicJustice::FriendlyFireBlocked(law.officers[0], world.playerPosition));
    CivicJustice::Update(.05f);
    assert(law.officers[0].weapon.GetRounds() == rounds - 1);
}
void TestHospitalAllCauses()
{
    Exterior();
    auto &law = CivicJustice::State();
    assert(law.hospitals.size() == 5);
    for (const auto &site : law.hospitals)
    {
        assert(!CivicJustice::Solid(site.position, .3f));
    }
    Stats().level = 20;
    Stats().experience = game::MineLevel::ExperienceForLevel(20) + 50;
    Stats().credits = 1000;
    Stats().salvage = 11;
    Stats().health = 0;
    law.infamy = 80;
    auto before = World().playerPosition;
    HospitalRecovery::Update(0);
    assert(HospitalRecovery::Active() && HospitalRecovery::Opacity() == 0);
    HospitalRecovery::Update(.4f);
    assert(HospitalRecovery::Opacity() > .4f && law.deaths == 0);
    assert(Game::Distance(before, World().playerPosition) < .001f && Stats().credits == 1000);
    HospitalRecovery::Update(.5f);
    assert(law.deaths == 1 && Stats().level == 19 && Stats().credits == 800 && Stats().salvage == 9);
    assert(Stats().experience == game::MineLevel::ExperienceForLevel(19));
    assert(law.infamy == 80 && law.wanted == 0 && Stats().health == Stats().maxHealth);
    assert(Game::Distance(World().playerPosition, law.hospitals[size_t(law.hospital)].position) < .01f);
    HospitalRecovery::Update(3);
    HospitalRecovery::Update(3);
    assert(!HospitalRecovery::Active() && law.deaths == 1 && Stats().credits == 800);
    Stats().level = 1;
    Stats().credits = 1;
    Stats().salvage = 0;
    Stats().health = 0;
    HospitalRecovery::Begin();
    HospitalRecovery::Update(3);
    assert(Stats().level == 1 && Stats().credits == 0 && Stats().salvage == 0 && law.deaths == 2);
    Exterior();
    auto &mine = game::GameLevels::Mine();
    mine.Enter(true);
    auto quest = mine.GetState().quest.GetStage();
    Stats().health = 0;
    HospitalRecovery::Update(0);
    HospitalRecovery::Update(3);
    assert(!mine.IsActive() && mine.GetState().quest.GetStage() == quest && Stats().health > 0);
}
void TestOutOfFovDamageAndActiveSearch()
{
    Exterior();
    auto &w = Game::Get().GetState();
    auto &law = CivicJustice::State();
    w.playerPosition = {0.f, 0.f};
    CivicJustice::Report(Offense::AssaultOfficer, {0.f, 0.f});
    law.officers.clear();
    SecurityOfficer officer;
    officer.id = 9001;
    officer.position = {4.f, 0.f};
    officer.lastKnown = {4.f, 0.f};
    officer.facing.yaw = 0.f; // Facing +X, directly AWAY from the player at (0, 0).
    officer.tier = 1;
    officer.health = 80;
    law.officers.push_back(officer);
    assert(!CivicJustice::CanSee(law.officers[0], w.playerPosition));
    // Shooting/hitting the officer from behind must immediately turn them toward the attacker and update lastKnown.
    assert(CivicCombat::DamageOfficer(0, 12, {1.f, 0.f}, true));
    assert(Game::Distance(law.officers[0].lastKnown, w.playerPosition) < 0.05f);
    assert(CivicJustice::CanSee(law.officers[0], w.playerPosition));
    assert(law.officers[0].threat.Known());

    // When sight is lost while wanted, the officer must actively sweep beyond lastKnown instead of stalling in place.
    law.officers[0].position = {10.f, 10.f};
    law.officers[0].lastKnown = {10.f, 10.f};
    law.officers[0].searchAnchor = {10.f, 10.f};
    law.officers[0].searchStep = 0;
    law.officers[0].hasSearchTarget = false;
    law.officers[0].impact = {};
    law.officers[0].facing.yaw = 0.f;
    law.officers[0].threat.Remember(ai::Stimulus::Report, 6.f);
    w.playerPosition = {-30.f, -30.f}; // Out of sight range.
    const Vector2 startPos = law.officers[0].position;
    for (int i = 0; i < 45; ++i)
    {
        CivicJustice::Update(0.05f);
    }
    assert(law.officers[0].searchStep >= 1);
    assert(Game::Distance(law.officers[0].position, startPos) > 1.2f);
}
void TestMassCollisionsAndRagdoll()
{
    Exterior();
    auto &w = World();
    const Vector2 start = Open(0);
    w.residents = {Person(start)};
    auto &resident = w.residents.front();
    // Lethal high-impulse vehicle strike launches resident backward in ballistic ragdoll flight.
    assert(CivicCombat::DamageResident(0, 200, {7.5f, 0.f}, false));
    assert(resident.health == 0 && resident.impact.ragdoll);
    assert(resident.impact.verticalVelocity > 1.5f);
    float peakHeight = 0.f;
    float peakTumble = 0.f;
    for (int i = 0; i < 160; ++i)
    {
        BodyCollision::Update(1.f / 60);
        peakHeight = (std::max)(peakHeight, resident.impact.height);
        peakTumble = (std::max)(peakTumble, std::fabs(resident.impact.ragdollPitch));
    }
    assert(peakHeight > .35f);
    assert(peakTumble > .8f);
    assert(resident.position.x > start.x + 1.5f);
    assert(resident.impact.height == 0.f);
    assert(std::hypot(resident.impact.velocity.x, resident.impact.velocity.y) < .15f);
    // Universal ragdoll: low-impulse gunshot/zero-impulse death also triggers ragdoll collapse and settles cleanly.
    w.residents.push_back(Person({start.x + 2.f, start.y}));
    assert(CivicCombat::DamageResident(1, 200, {.5f, 0.f}, false));
    assert(w.residents[1].health == 0 && w.residents[1].impact.ragdoll);
    for (int i = 0; i < 140; ++i)
    {
        BodyCollision::Update(1.f / 60);
    }
    assert(w.residents[1].impact.height == 0.f);
    // Dead officer ragdoll settles to ground (never frozen mid-air) and live flanking officer never flickers yaw.
    auto &law = CivicJustice::State();
    law.wanted = 2;
    law.heat = 80.f;
    law.identified = true;
    SecurityOfficer off;
    off.id = 9001;
    off.position = {start.x + 5.f, start.y};
    off.lastKnown = start;
    off.tier = 2;
    off.health = 80;
    off.facing.yaw = kPi;
    off.threat.Observe(true, 10.f);
    law.officers = {off};
    w.playerPosition = start;
    float maxYawJump = 0.f;
    float lastYaw = law.officers[0].facing.yaw;
    for (int i = 0; i < 30; ++i)
    {
        CivicJustice::Update(1.f / 60);
        const float jump = std::fabs(std::remainder(law.officers[0].facing.yaw - lastYaw, 2 * kPi));
        maxYawJump = (std::max)(maxYawJump, jump);
        lastYaw = law.officers[0].facing.yaw;
    }
    assert(maxYawJump < .45f);
    assert(CivicCombat::DamageOfficer(0, 200, {4.5f, 0.f}, true));
    assert(law.officers[0].health == 0 && law.officers[0].impact.ragdoll);
    for (int i = 0; i < 160; ++i)
    {
        BodyCollision::Update(1.f / 60);
        CivicJustice::Update(1.f / 60);
    }
    assert(law.officers[0].impact.height == 0.f);
    // Vehicle mass classes reflect sedan vs heavy hauler and traffic impulse moves & damps cleanly.
    assert(TrafficSystem::VehicleMass(3) > TrafficSystem::VehicleMass(0));
    auto &traffic = Overworld::Traffic();
    traffic.Reset();
    traffic.Update(w, .05f);
    assert(!traffic.Vehicles().empty());
    const auto carId = traffic.Vehicles().front().id;
    traffic.ApplyImpulse(carId, {3.5f, 0.f}, .8f, .05f, .06f);
    assert(std::hypot(traffic.Vehicles().front().knockVelocity.x, traffic.Vehicles().front().knockVelocity.y) > 2.f);
    for (int i = 0; i < 60; ++i)
    {
        traffic.Update(w, 1.f / 60);
    }
    for (const auto &v : traffic.Vehicles())
    {
        if (v.id == carId)
        {
            assert(std::hypot(v.knockVelocity.x, v.knockVelocity.y) < .2f);
            break;
        }
    }
}
} // namespace
int main()
{
    TestResponseScalingAndDispatch();
    TestSeverityAndMemory();
    TestFireMeleeAndWalls();
    TestBodiesAndVehicles();
    TestVehicleWreckLifecycle();
    TestHighSpeedOverlapRecovery();
    TestMountedImpactControls();
    TestNavigationProgress();
    TestPolice();
    TestSecuritySpreadAndEvasion();
    TestUnidentifiedEscapeAndVision();
    TestQualifyingDamageAndAircraft();
    TestPerceptionAndRememberedPositions();
    TestCooperativeShotHold();
    TestHospitalAllCauses();
    TestOutOfFovDamageAndActiveSearch();
    TestMassCollisionsAndRagdoll();
    Game::Get().Reset();
    std::cout
        << "Crime, combat, physical contact, cross-city reputation, security and hospital checks passed.\n";
}
