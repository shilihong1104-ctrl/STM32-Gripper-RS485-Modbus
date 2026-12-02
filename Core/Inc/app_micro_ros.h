/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : app_micro_ros.h
  * @brief          : micro-ROS 节点 API (夹爪执行节点 + 闭环联动)
  *
  * 闭环: sub /bearing/health_alarm → 收到 True → 触发 motor_protect 降级
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef APP_MICRO_ROS_H
#define APP_MICRO_ROS_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"
#include "cmsis_os2.h"

/* 业务层需要实现的钩子 (弱符号兜底) */
#ifndef MOTOR_PROTECT_ENGAGE
  #define MOTOR_PROTECT_ENGAGE()  do {} while(0)
#endif
#ifndef MOTOR_PROTECT_RELEASE
  #define MOTOR_PROTECT_RELEASE() do {} while(0)
#endif

/* 公开 API */
void micro_ros_init(void);
void micro_ros_spin(void);
void micro_ros_publish_joints(const float joints[5], const bool stalled[5]);
bool micro_ros_is_in_protection(void);
void micro_ros_task(void *argument);

#ifdef __cplusplus
}
#endif

#endif /* APP_MICRO_ROS_H */
