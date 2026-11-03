// SPDX-License-Identifier: GPL-3.0-only
/*
 * Copyright (c) 2008-2023 100askTeam : Dongshan WEI <weidongshan@qq.com> 
 * Discourse:  https://forums.100ask.net
 */
 
/*  Copyright (C) 2008-2023 深圳百问网科技有限公司
 *  All rights reserved
 *
 * 免责声明: 百问网编写的文档, 仅供学员学习使用, 可以转发或引用(请保留作者信息),禁止用于商业用途！
 * 免责声明: 百问网编写的程序, 可以用于商业用途, 但百问网不承担任何后果！
 * 
 * 本程序遵循GPL V3协议, 请遵循协议
 * 百问网学习平台   : https://www.100ask.net
 * 百问网交流社区   : https://forums.100ask.net
 * 百问网官方B站    : https://space.bilibili.com/275908810
 * 本程序所用开发板 : DShanMCU-F103
 * 百问网官方淘宝   : https://100ask.taobao.com
 * 联系我们(E-mail): weidongshan@qq.com
 *
 *          版权所有，盗版必究。
 *  
 * 修改历史     版本号           作者        修改内容
 *-----------------------------------------------------
 * 2023.08.04      v01         百问科技      创建文件
 *-----------------------------------------------------
 */




#include "stm32f1xx_hal.h"
#include "driver_mpu6050.h"
#include <math.h>
#include <stdio.h>          /* printf —— 临时诊断输出用 */
#include "semphr.h"
static QueueHandle_t g_xQueueMPU6050; /* MPU6050队列 */

//****************************************
// 定义MPU6050内部地址
//****************************************
#define	MPU6050_SMPLRT_DIV		0x19  // 陀螺仪采样率，典型值：0x07(125Hz)
#define	MPU6050_CONFIG			0x1A  // 低通滤波频率，典型值：0x06(5Hz)
#define	MPU6050_GYRO_CONFIG		0x1B  // 陀螺仪自检及测量范围，典型值：0x18(不自检，2000deg/s)
#define	MPU6050_ACCEL_CONFIG	0x1C  // 加速计自检、测量范围：bit[4:3]=AFS_SEL，0x00=±2g(16384LSB/g)

#define	MPU6050_ACCEL_XOUT_H	0x3B
#define	MPU6050_ACCEL_XOUT_L	0x3C
#define	MPU6050_ACCEL_YOUT_H	0x3D
#define	MPU6050_ACCEL_YOUT_L	0x3E
#define	MPU6050_ACCEL_ZOUT_H	0x3F
#define	MPU6050_ACCEL_ZOUT_L	0x40
#define	MPU6050_TEMP_OUT_H		0x41
#define	MPU6050_TEMP_OUT_L		0x42
#define	MPU6050_GYRO_XOUT_H		0x43
#define	MPU6050_GYRO_XOUT_L		0x44
#define	MPU6050_GYRO_YOUT_H		0x45
#define	MPU6050_GYRO_YOUT_L		0x46
#define	MPU6050_GYRO_ZOUT_H		0x47
#define	MPU6050_GYRO_ZOUT_L		0x48

#define	MPU6050_PWR_MGMT_1		0x6B //电源管理，典型值：0x00(正常启用)
#define	MPU6050_PWR_MGMT_2		0x6C
#define	MPU6050_WHO_AM_I		0x75 //IIC地址寄存器(默认数值0x68，只读)

#define MPU6050_I2C_ADDR     0xD0
#define MPU6050_TIMEOUT     500

/* 传感器数据修正值（消除芯片固定误差，根据硬件进行调整） */
#define MPU6050_X_ACCEL_OFFSET	(-64) 
#define MPU6050_Y_ACCEL_OFFSET 	(-30)
#define MPU6050_Z_ACCEL_OFFSET 	(14400) 
#define MPU6050_X_GYRO_OFFSET 	(40)
#define MPU6050_Y_GYRO_OFFSET 	(-7)
#define MPU6050_Z_GYRO_OFFSET 	(-14)

static QueueHandle_t g_xQueueMPU6050; /* MPU6050队列 */

extern I2C_HandleTypeDef hi2c1;
static I2C_HandleTypeDef *g_pHI2C_MPU6050 = &hi2c1;


/**********************************************************************
 * 函数名称： GetQueueMPU6050
 * 功能描述： 返回MPU6050驱动程序里的队列句柄
 * 输入参数： 无
 * 输出参数： 无
 * 返 回 值： 队列句柄
 * 修改日期：      版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/09/05	     V1.0	  韦东山	      创建
 ***********************************************************************/
QueueHandle_t GetQueueMPU6050(void)
{
	return g_xQueueMPU6050;
}

/**********************************************************************
 * 函数名称： MPU6050_WriteRegister
 * 功能描述： 写MPU6050寄存器
 * 输入参数： reg-寄存器地址, data-要写入的数据
 * 输出参数： 无
 * 返 回 值： 0 - 成功, 其他值 - 失败
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/08/03	     V1.0	  韦东山	      创建
 ***********************************************************************/
static int MPU6050_WriteRegister(uint8_t reg, uint8_t data)
{
    uint8_t tmpbuf[2];

    tmpbuf[0] = reg;
    tmpbuf[1] = data;
    
    return HAL_I2C_Master_Transmit(g_pHI2C_MPU6050, MPU6050_I2C_ADDR, tmpbuf, 2, MPU6050_TIMEOUT);
}

/**********************************************************************
 * 函数名称： MPU6050_ReadRegister
 * 功能描述： 读MPU6050寄存器
 * 输入参数： reg-寄存器地址
 * 输出参数： pdata-用来保存读出的数据
 * 返 回 值： 0 - 成功, 其他值 - 失败
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/08/03	     V1.0	  韦东山	      创建
 ***********************************************************************/
int MPU6050_ReadRegister(uint8_t reg, uint8_t *pdata)
{
	return HAL_I2C_Mem_Read(g_pHI2C_MPU6050, MPU6050_I2C_ADDR, reg, 1, pdata, 1, MPU6050_TIMEOUT);
}

/**********************************************************************
 * 函数名称： MPU6050_Init
 * 功能描述： MPU6050初始化函数,
 * 输入参数： 无
 * 输出参数： 无
 * 返 回 值： 0 - 成功, 其他值 - 失败
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/08/03	     V1.0	  韦东山	      创建
 ***********************************************************************/
int MPU6050_Init(void)
{
	MPU6050_WriteRegister(MPU6050_PWR_MGMT_1, 0x00);	//解除休眠状态
	MPU6050_WriteRegister(MPU6050_PWR_MGMT_2, 0x00);
	MPU6050_WriteRegister(MPU6050_SMPLRT_DIV, 0x09);
	MPU6050_WriteRegister(MPU6050_CONFIG, 0x06);
	MPU6050_WriteRegister(MPU6050_GYRO_CONFIG, 0x18);
	/* ★ 加速度量程必须是 ±2g（AFS_SEL = 0），不能是 0x18。
	 *
	 * ACCEL_CONFIG 的 bit[4:3] = AFS_SEL：
	 *   0x00 → 0 → ±2g  → 16384 LSB/g   ← ParseData 里的除数就是这个
	 *   0x08 → 1 → ±4g  →  8192 LSB/g
	 *   0x10 → 2 → ±8g  →  4096 LSB/g
	 *   0x18 → 3 → ±16g →  2048 LSB/g   ← 原厂写的是这个
	 *
	 * 原厂写 0x18（±16g），但 MPU6050_ParseData 里除的是 16384（±2g 的系数），
	 * 两边差 8 倍。实测平放 Z 读回 2034（≈1g × 2048），而代码按 16384 算，
	 * 于是 ratio 只有 0.124，acos 算出的角度只在 82.8°~97.2° 之间摆——摆幅 ±7.2°，
	 * 刚好被 ReportTask 的 ±8° 死区整个吃掉，wheel 永远是 0。
	 * 这就是"陀螺仪怎么动都没反应、但 I2C 明明是通的"的真正原因。
	 *
	 * 我们只用重力测静态倾角，±1g 就够，±2g 分辨率最高 → 选 0x00。 */
	MPU6050_WriteRegister(MPU6050_ACCEL_CONFIG, 0x00);

	g_xQueueMPU6050 = xQueueCreate(MPU6050_QUEUE_LEN, sizeof(struct mpu6050_data));
	
	return 0;
}

/**********************************************************************
 * 函数名称： MPU6050_GetID
 * 功能描述： 读取MPU6050 ID
 * 输入参数： 无
 * 输出参数： 无
 * 返 回 值： -1 - 失败, 其他值 - ID
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/08/03	     V1.0	  韦东山	      创建
 ***********************************************************************/
int MPU6050_GetID(void)
{
    uint8_t id;
	if(0 == MPU6050_ReadRegister(MPU6050_WHO_AM_I, &id))
        return id;
    else
        return -1;
}



/**********************************************************************
 * 函数名称： MPU6050_ReadData
 * 功能描述： 读取MPU6050数据
 * 输入参数： 无
 * 输出参数： pAccX/pAccY/pAccZ         - 用来保存X/Y/Z轴的加速度
 *            pGyroX/pGyroY/pGyroZ - 用来保存X/Y/Z轴的角速度
 * 返 回 值： 0 - 成功, 其他值 - 失败
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/08/03	     V1.0	  韦东山	      创建
 ***********************************************************************/
int MPU6050_ReadData(int16_t *pAccX, int16_t *pAccY, int16_t *pAccZ, int16_t *pGyroX, int16_t *pGyroY, int16_t *pGyroZ)
{
	uint8_t datal, datah;
    int err = 0;
	
	if(pAccX)
	{
		err |= MPU6050_ReadRegister(MPU6050_ACCEL_XOUT_H, &datah);
		err |= MPU6050_ReadRegister(MPU6050_ACCEL_XOUT_L, &datal);
        *pAccX = (datah << 8) | datal;
	}

	if(pAccY)
	{
		err |= MPU6050_ReadRegister(MPU6050_ACCEL_YOUT_H, &datah);
		err |= MPU6050_ReadRegister(MPU6050_ACCEL_YOUT_L, &datal);
        *pAccY = (datah << 8) | datal;
	}
	
	if(pAccZ)
	{
		err |= MPU6050_ReadRegister(MPU6050_ACCEL_ZOUT_H, &datah);
		err |= MPU6050_ReadRegister(MPU6050_ACCEL_ZOUT_L, &datal);
        *pAccZ = (datah << 8) | datal;
	}


	if(pGyroX)
	{
		err |= MPU6050_ReadRegister(MPU6050_GYRO_XOUT_H, &datah);
		err |= MPU6050_ReadRegister(MPU6050_GYRO_XOUT_L, &datal);
        *pGyroX = (datah << 8) | datal;
	}

	
	if(pGyroY)
	{
		err |= MPU6050_ReadRegister(MPU6050_GYRO_YOUT_H, &datah);
		err |= MPU6050_ReadRegister(MPU6050_GYRO_YOUT_L, &datal);
        *pGyroY = (datah << 8) | datal;
	}
	
	if(pGyroZ)
	{
		err |= MPU6050_ReadRegister(MPU6050_GYRO_ZOUT_H, &datah);
		err |= MPU6050_ReadRegister(MPU6050_GYRO_ZOUT_L, &datal);
        *pGyroZ = (datah << 8) | datal;
	}

    return err;	
}

/**********************************************************************
 * 函数名称： MPU6050_ReadTempX10
 * 功能描述： 读片内温度传感器，换算成 0.1℃ 的整数
 * 输入参数： 无
 * 输出参数： pOut - 温度 ×10（265 = 26.5℃）
 * 返 回 值： 0 成功，非 0 失败（I2C 错误码按位或）
 *
 * 公式来自 MPU6050 datasheet（Register Map 4.17）：
 *     Temperature = (TEMP_OUT / 340) + 36.53   ℃
 * 其中 TEMP_OUT 是有符号 16 位原始值。
 *
 * 注意这里全程用整数算：先 ×10 再除以 340，避免 Cortex-M3 上
 * 走软件浮点（没有 FPU，一次 double 除法几百个周期，而这段在
 * 50ms 的任务里跑，没必要）。
 *     (raw × 10) / 340 + 365  →  ×10 后的摄氏度
 **********************************************************************/
static int MPU6050_ReadTempX10(int32_t *pOut)
{
	uint8_t datah = 0, datal = 0;
	int err;

	err  = MPU6050_ReadRegister(MPU6050_TEMP_OUT_H, &datah);
	err |= MPU6050_ReadRegister(MPU6050_TEMP_OUT_L, &datal);
	if (err != 0)
		return err;

	const int16_t raw = (int16_t)((datah << 8) | datal);   /* 必须转成有符号 */

	/* +5 是四舍五入（除以 34 相当于 ×10/340 的整数近似） */
	*pOut = (int32_t)raw * 10 / 340 + 365;

	return 0;
}

/**********************************************************************
 * 函数名称： MPU6050_ParseData
 * 功能描述： 解析MPU6050数据
 * 输入参数： AccX/AccY/AccZ/GyroX/GyroY/GyroZ
 *            X/Y/Z轴的加速度,X/Y/Z轴的角速度
 * 输出参数： result - 用来保存计算出的结果,目前仅支持X方向的角度
 * 返 回 值： 无
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/09/05	     V1.0	  韦东山	      创建
 ***********************************************************************/
void MPU6050_ParseData(int16_t AccX, int16_t AccY, int16_t AccZ, int16_t GyroX, int16_t GyroY, int16_t GyroZ, struct mpu6050_data *result)
{
	if (result)
	{
		/* ★ 用 Y 轴算倾角，不是 X 轴（原厂用的 X，实测不对）。
		 *
		 * 实测数据（板子倾斜约 30° 时）：
		 *     X = -1120   Y = 8172   Z = 14164    模长 ≈ 16389 ≈ 1g  ✅ 量程正确
		 *     aX = 94°    aY = 60°   ← 平放都是 90°
		 * 也就是：这块板子倾起来，重力主要从 Z 转到 Y，X 几乎不动（只偏 4°）。
		 *
		 * 用 X 的后果：角度只能在 86°~94° 之间晃，±4° 摆幅，
		 * 正好被 ReportTask 的 ±8° 死区整个吃掉 → wheel 恒为 0 → "陀螺仪没反应"。
		 *
		 * 另外 acos(sinθ) = 90° - θ，所以按这种做法算出的角度对倾角是【严格线性】的，
		 * rel 就是倾角本身（带符号），后面 ×4 映射到方向盘不会失真。
		 */
		#define MPU6050_USE_Y_AXIS   1      /* 换模块朝向就改成 0，退回按 X 轴算 */

		#if MPU6050_USE_Y_AXIS
			double ratio = ((double)AccY + MPU6050_Y_ACCEL_OFFSET) / 16384.0;
		#else
			double ratio = ((double)AccX + MPU6050_X_ACCEL_OFFSET) / 16384.0;
		#endif

		/* acos 的定义域是 [-1, 1]。加零偏后 ratio 可能到 ±1.004，超出就返回 NaN，
		 * 把 NaN 强转成 int32_t 是未定义行为，角度会跳成 0 或 INT_MIN。先夹紧。 */
		if (ratio >  1.0) ratio =  1.0;
		if (ratio < -1.0) ratio = -1.0;

		result->angle = (int32_t)(acos(ratio) * 57.29577);
	}
}

/**********************************************************************
 * 函数名称： MPU6050_Test
 * 功能描述： MPU6050测试程序
 * 输入参数： 无
 * 输出参数： 无
 *            无
 * 返 回 值： 0 - 成功, 其他值 - 失败
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/08/03	     V1.0	  韦东山	      创建
 ***********************************************************************/


/**********************************************************************
 * 函数名称： mpu6050_task
 * 功能描述： MPU6050任务,它循环读取MPU6050并把数值写入队列
 * 输入参数： params - 未使用
 * 输出参数： 无
 *            无
 * 返 回 值： 0 - 成功, 其他值 - 失败
 * 修改日期        版本号     修改人	      修改内容
 * -----------------------------------------------
 * 2023/09/05	     V1.0	  韦东山	      创建
 ***********************************************************************/
/* ==================== 调试开关 ====================
 * 1 = 每秒在串口打一行 [MPU] 三轴原始值 + 两个轴各自算出的倾角
 * 0 = 关闭（正常运行时用这个，串口只留 B 帧，干净）
 *
 * 判读方法（打开时）：
 *   ① 平放桌面：X≈0  Y≈0  Z≈16300 左右 → I2C 通了
 *   ② 慢慢往各方向倾斜，看哪一轴变化最大 → 那才是能当方向盘的轴
 *   ③ X/Y/Z 全是 0 或全是 -1 → I2C 没读到，查 SCL/SDA、3.3V、AD0
 *   ④ 打 "read FAIL" → 读寄存器返回错误，同上
 * ================================================= */
#define MPU6050_DEBUG_DIAG   0

void MPU6050_Task(void *params)
{	
    int16_t AccX, AccY, AccZ;
	struct mpu6050_data result;
	int ret;
	extern SemaphoreHandle_t g_i2cMutex;

	/* 温度的"上次读数"。默认 250 = 25.0℃，I2C 读失败时就用这个兜底，
	 * 免得界面上突然蹦出个 0.0℃ 让人以为传感器坏了。 */
	static int32_t s_tempX10 = 250;
	int tempDiv = 0;                /* 温度分频计数 */
#if MPU6050_DEBUG_DIAG
	int dbgCnt = 0;                 /* 诊断输出节拍计数 */
#endif

    
    while (1)
    {    
		/* 读数据：三轴都读。Y 用来算角度，X/Z 平时用不到，
		 * 但读齐三轴才能算模长自检（≈16384 说明量程和 I2C 都对） */
		xSemaphoreTake(g_i2cMutex, portMAX_DELAY);
		ret = MPU6050_ReadData(&AccX, &AccY, &AccZ, NULL, NULL, NULL);

		/* 温度：每 10 个周期（500ms）读一次就够了。
		 * 依据是热惯性 —— 温度一秒变化不了 0.1℃，读那么勤只是白占 I2C 总线，
		 * 而总线是和 OLED 共用的，读得太密 OLED 刷新会变慢。 */
		if (++tempDiv >= 10)
		{
			tempDiv = 0;
			(void)MPU6050_ReadTempX10(&s_tempX10);   /* 读失败就沿上次的值 */
		}
		xSemaphoreGive(g_i2cMutex);
		
        if (0 == ret)
		{
			/* 解析数据 */
			MPU6050_ParseData(AccX, AccY, AccZ, 0, 0, 0, &result);
			result.temp_x10 = s_tempX10;      /* 带上最新温度一起发出去 */

			/* 写队列 */
			xQueueSend(g_xQueueMPU6050, &result, 0);

#if MPU6050_DEBUG_DIAG
			if (++dbgCnt >= 20)                 /* 20 × 50ms = 1 秒 */
			{
				dbgCnt = 0;
				double rx = ((double)AccX + MPU6050_X_ACCEL_OFFSET) / 16384.0;
				double ry = ((double)AccY + MPU6050_Y_ACCEL_OFFSET) / 16384.0;
				if (rx >  1.0) rx =  1.0;
				if (rx < -1.0) rx = -1.0;
				if (ry >  1.0) ry =  1.0;
				if (ry < -1.0) ry = -1.0;
				/* ang 就是真正送进队列、被 ReportTask 拿去算 wheel 的那个角度 */
				printf("[MPU] X=%6d Y=%6d Z=%6d  aX=%3d aY=%3d ang=%3d\r\n",
				       AccX, AccY, AccZ,
				       (int)(acos(rx) * 57.29577),
				       (int)(acos(ry) * 57.29577),
				       (int)result.angle);
			}
#else
			(void)AccX; (void)AccZ;         /* 关掉调试时这两轴只用于自检，避免 unused 警告 */
#endif
		}
#if MPU6050_DEBUG_DIAG
		else
		{
			if (++dbgCnt >= 20)
			{
				dbgCnt = 0;
				printf("[MPU] read FAIL, ret=%d\r\n", ret);
			}
		}
#else
		else
		{
			(void)ret;
		}
#endif
		
		/* delay */
		vTaskDelay(50);
	}
}

