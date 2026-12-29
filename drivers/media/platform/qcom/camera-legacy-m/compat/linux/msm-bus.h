/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * msm_bus bandwidth votes: mainline has no msm_bus. compat/msm_bus_icc.c
 * takes them to the paths of qcom,bus-paths of the qcom,msm-cam node.
 *
 * Copyright (c) 2026, hiru <rlawoehd187@naver.com>
 */
#ifndef __CAMLM_MSM_BUS_H
#define __CAMLM_MSM_BUS_H

#include <linux/of.h>

#include <linux/types.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

struct msm_bus_vectors {
	int src;
	int dst;
	u64 ab;
	u64 ib;
};

struct msm_bus_paths {
	int num_paths;
	struct msm_bus_vectors *vectors;
};

struct msm_bus_lat_vectors;

struct msm_bus_scale_pdata {
	struct msm_bus_paths *usecase;
	struct msm_bus_lat_vectors *usecase_lat;
	int num_usecases;
	const char *name;
	unsigned int active_only;
};

uint32_t camlm_bus_register_client(struct msm_bus_scale_pdata *pdata);
int camlm_bus_update_request(uint32_t handle, unsigned int index);
void camlm_bus_unregister_client(uint32_t handle);
struct msm_bus_scale_pdata *camlm_bus_cl_get_pdata(struct platform_device *pdev);

static inline uint32_t
msm_bus_scale_register_client(struct msm_bus_scale_pdata *pdata)
{
	return camlm_bus_register_client(pdata);
}

static inline int msm_bus_scale_client_update_request(uint32_t cl,
						      unsigned int index)
{
	return camlm_bus_update_request(cl, index);
}

static inline void msm_bus_scale_unregister_client(uint32_t cl)
{
	camlm_bus_unregister_client(cl);
}

static inline struct msm_bus_scale_pdata *
msm_bus_cl_get_pdata(struct platform_device *pdev)
{
	return camlm_bus_cl_get_pdata(pdev);
}

static inline void msm_bus_cl_clear_pdata(struct msm_bus_scale_pdata *pdata)
{
}

#endif
