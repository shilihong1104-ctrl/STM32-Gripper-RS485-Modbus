/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : app_micro_ros.c
  * @brief          : micro-ROS 节点 - 夹爪执行节点 ROS 桥接 (闭环联动)
  *
  * 核心逻辑:
  *   sub  /bearing/health_alarm  (bool)  → 收到 True → 触发 motor_protect 降级
  *   sub  /arm/ctrl              (u8)   → 上位机远程指令 (预留)
  *   pub  /arm/joint_status      (自定义) → 5 轴当前关节角 + 堵转状态
  *   pub  /arm/protected         (bool)  → 是否已进入降级模式
  *
  * 依赖: 同 Bearing-flaw-detection-and-prediction, micro_ros_setup 在 Ubuntu 生成
  ******************************************************************************
  */
/* USER CODE END Header */

#include "app_micro_ros.h"
#include "main.h"
#include <stdio.h>
#include <string.h>

#include "rcl/rcl.h"
#include "rclc/rclc.h"
#include "rclc/executor.h"
#include "std_msgs/msg/u_int8.h"
#include "std_msgs/msg/bool.h"
#include "sensor_msgs/msg/joint_state.h"

/* USER CODE BEGIN PV */
#define RCLC_EXECUTOR_HANDLES 4

rcl_node_t      g_node;
rclc_executor_t g_executor;
rclc_support_t  g_support;
rcl_allocator_t g_allocator;

/* Publishers */
rcl_publisher_t g_joint_pub;    /* sensor_msgs/JointState - 5 轴 */
rcl_publisher_t g_protected_pub;/* std_msgs/Bool - 是否降级 */

/* Subscribers */
rcl_subscription_t g_alarm_sub;
rcl_subscription_t g_ctrl_sub;
std_msgs__msg__Bool   g_alarm_msg;
std_msgs__msg__UInt8  g_ctrl_msg;

/* 业务层只读镜像 (executor 写, motor_protect 读) */
static volatile bool g_in_protection = false;

/* USER CODE END PV */

/* USER CODE BEGIN 0 */

/* ------ 闭环联动回调: bearing_node 告警 ------ */
static void bearing_alarm_callback(const void *msg_in)
{
    const std_msgs__msg__Bool *m = (const std_msgs__msg__Bool *)msg_in;
    if (m->data == true) {
        printf("[microros] bearing_alarm=True -> engage motor_protect\n");
        g_in_protection = true;
        MOTOR_PROTECT_ENGAGE();   /* 业务层实现: 降速 50% + 减载 + 堵转保护加强 */
    } else {
        g_in_protection = false;
        MOTOR_PROTECT_RELEASE();
    }
}

/* ------ 预留: 上位机远程指令 ------ */
static void arm_ctrl_callback(const void *msg_in)
{
    (void)msg_in;
    /* 0=idle 1=grip 2=release ... 业务层按需实现 */
}

/* USER CODE END 0 */

/* USER CODE BEGIN 1 */

/* 业务层查询是否已进入降级模式 */
bool micro_ros_is_in_protection(void) { return g_in_protection; }

/**
 * @brief  micro-ROS 初始化
 *
 * 硬件依赖: USART2 (PA2=TX PA3=RX) + GPDMA1 + NVIC —— GripperCtrl.ioc 已配好
 */
void micro_ros_init(void)
{
    rcl_ret_t rc;

    extern bool platform_create_transport(void);
    if (!platform_create_transport()) {
        printf("[micro-ROS] transport create failed\n");
        return;
    }

    g_allocator = rcl_get_default_allocator();

    rc = rclc_support_init(&g_support, 0, NULL, &g_allocator);
    if (rc != RCL_RET_OK) goto fail;

    rc = rclc_node_init_default(&g_node, "gripper_node", "", &g_support);
    if (rc != RCL_RET_OK) goto fail;

    /* ---- publishers ---- */
    rc  = rclc_publisher_init_default(&g_joint_pub, &g_node,
                                      ROSIDL_GET_MSG_TYPE_SUPPORT(sensor_msgs, msg, JointState),
                                      "/arm/joint_status");
    rc |= rclc_publisher_init_default(&g_protected_pub, &g_node,
                                       ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Bool),
                                       "/arm/protected");
    if (rc != RCL_RET_OK) goto fail;

    /* ---- subscribers ---- */
    rc  = rclc_subscription_init_default(&g_alarm_sub, &g_node,
                                          ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Bool),
                                          "/bearing/health_alarm");
    rc |= rclc_subscription_init_default(&g_ctrl_sub, &g_node,
                                          ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, UInt8),
                                          "/arm/ctrl");
    if (rc != RCL_RET_OK) goto fail;

    /* ---- executor ---- */
    rc = rclc_executor_init(&g_executor, &g_support.context,
                            RCLC_EXECUTOR_HANDLES, &g_allocator);
    rc |= rclc_executor_add_subscription(&g_executor, &g_alarm_sub,
                                         &g_alarm_msg, &bearing_alarm_callback, ON_NEW_DATA);
    rc |= rclc_executor_add_subscription(&g_executor, &g_ctrl_sub,
                                         &g_ctrl_msg, &arm_ctrl_callback, ON_NEW_DATA);
    if (rc != RCL_RET_OK) goto fail;

    printf("[micro-ROS] gripper_node init OK, closed-loop link /bearing/health_alarm engaged\n");
    return;
fail:
    printf("[micro-ROS] init FAILED rc=%d\n", rc);
}

void micro_ros_spin(void)
{
    rclc_executor_spin_some(&g_executor, RCL_MS_TO_NS(50));
}

/**
 * @brief  业务层周期调用: 发布当前关节状态
 * @param joints   5 轴当前角 (rad)
 * @param stalled  5 轴堵转标志数组
 */
void micro_ros_publish_joints(const float joints[5], const bool stalled[5])
{
    static sensor_msgs__msg__JointState js;
    memset(&js, 0, sizeof(js));
    js.name.size = 5;
    js.name.data = (rosidl_runtime_c__String*)alloca(5 * sizeof(rosidl_runtime_c__String));
    js.position.size = 5;
    js.position.data = (double*)alloca(5 * sizeof(double));
    for (int i = 0; i < 5; i++) {
        char buf[8];
        snprintf(buf, sizeof(buf), "j%d", i);
        rosidl_runtime_c__String__assign(&js.name.data[i], buf);
        js.position.data[i] = (double)joints[i];
    }
    rcl_publish(&g_joint_pub, &js, NULL);

    std_msgs__msg__Bool prot = { .data = g_in_protection };
    rcl_publish(&g_protected_pub, &prot, NULL);
}

/* USER CODE END 1 */
