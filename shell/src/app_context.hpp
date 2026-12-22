#pragma once
namespace mrm {
class DeviceStore;
class HealthStore;
class PlanRunner;
namespace theme {
class PlanDialog;
}
struct AppContext {
    DeviceStore* store = nullptr;
    HealthStore* health = nullptr;
    PlanRunner* runner = nullptr;
    theme::PlanDialog* dialog = nullptr;
};
}  // namespace mrm
