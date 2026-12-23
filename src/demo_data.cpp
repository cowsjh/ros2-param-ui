// Mock-up data, taken from nav2_params.yaml. Goes away once the live side is in.
#include "demo_data.hpp"

std::vector<Param> demoParams()
{
  using T = Param::Type;
  using R = Param::Range;
  return {
    {.name = "controller_frequency", .type = T::Double, .value = 20.0, .yaml = 20.0, .readOnly = true},
    {.name = "failure_tolerance", .type = T::Double, .value = 0.3, .yaml = 0.3, .range = R{0, 1, 0.01, false}},
    {.name = "speed_limit_topic", .type = T::String, .value = "speed_limit", .yaml = "speed_limit"},
    {.name = "use_sim_time", .type = T::Bool, .value = true},
    {.name = "FollowPath.plugin", .type = T::String, .value = "nav2_mppi_controller::MPPIController",
      .yaml = "nav2_mppi_controller::MPPIController",
      .choices = {"nav2_mppi_controller::MPPIController",
        "nav2_rotation_shim_controller::RotationShimController",
        "nav2_regulated_pure_pursuit_controller::RegulatedPurePursuitController"}, .readOnly = false},
    {.name = "FollowPath.desired_linear_vel", .type = T::Double, .value = 0.15, .yaml = 0.15,
      .range = R{0, 0.26, 0.01, true}, .favorite = true},
    {.name = "FollowPath.lookahead_dist", .type = T::Double, .value = 0.25, .yaml = 0.25,
      .range = R{0, 1, 0.01, false}, .favorite = true},
    {.name = "FollowPath.transform_tolerance", .type = T::Double, .value = 1.0, .yaml = 1.0,
      .range = R{0, 2, 0.05, false}, .note = "Wi-Fi: TF up to ~0.6 s late (nav_check 2026-12-04)"},
    {.name = "FollowPath.use_collision_detection", .type = T::Bool, .value = true, .yaml = true},
    {.name = "general_goal_checker.xy_goal_tolerance", .type = T::Double, .value = 0.05, .yaml = 0.05,
      .range = R{0, 0.5, 0.01, false}},
    {.name = "general_goal_checker.stateful", .type = T::Bool, .value = true, .yaml = true},
    {.name = "goal_checker_plugins", .type = T::StringArray, .value = QVariantList{"general_goal_checker"},
      .yaml = QVariantList{"general_goal_checker"}},
  };
}
