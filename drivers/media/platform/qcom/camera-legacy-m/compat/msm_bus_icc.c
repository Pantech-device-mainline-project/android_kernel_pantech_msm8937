// SPDX-License-Identifier: GPL-2.0-only
/*
 * msm_bus bandwidth votes on the interconnect framework.
 *
 * camera_v2 asks msm_bus for use cases of one path each, from a master of
 * the multimedia NoC to the memory, or from the CPU to the camera registers.
 * Each master is an interconnect of a camera node, by name.
 * The votes are in bytes per second, as msm_bus took them.
 *
 * Copyright (c) 2026, hiru <rlawoehd187@naver.com>
 */

#include <linux/interconnect.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include <linux/msm-bus.h>
#include <linux/msm-bus-board.h>

#define CAMLM_BUS_CLIENTS	16

struct camlm_bus_client {
	struct msm_bus_scale_pdata *pdata;
	struct icc_path *path;
	bool used;
};

static struct camlm_bus_client camlm_bus_clients[CAMLM_BUS_CLIENTS];
static DEFINE_MUTEX(camlm_bus_lock);

static const struct {
	int src;
	const char *name;
} camlm_bus_paths[] = {
	{ MSM_BUS_MASTER_VFE, "vfe-mem" },
	{ MSM_BUS_MASTER_CPP, "cpp-mem" },
	{ MSM_BUS_MASTER_JPEG, "jpeg-mem" },
	{ MSM_BUS_MASTER_AMPSS_M0, "cpu-cfg" },
};

/*
 * The path of a master, on the device of the camera node that names it: the
 * VFE, the CPP, the JPEG encoder, and the ISPIF for the registers. Not on the
 * qcom,msm-cam node, which the others need first: waiting for the
 * interconnects would hold it up.
 */
static struct icc_path *camlm_bus_get_path(int src)
{
	struct platform_device *pdev;
	struct device_node *np;
	struct icc_path *path;
	const char *name;
	int i;

	for (i = 0; i < ARRAY_SIZE(camlm_bus_paths); i++)
		if (camlm_bus_paths[i].src == src)
			break;
	if (i == ARRAY_SIZE(camlm_bus_paths))
		return NULL;
	name = camlm_bus_paths[i].name;

	for_each_node_with_property(np, "interconnect-names")
		if (of_property_match_string(np, "interconnect-names",
					     name) >= 0)
			break;
	if (!np)
		return NULL;
	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return NULL;

	path = of_icc_get(&pdev->dev, name);
	put_device(&pdev->dev);
	if (IS_ERR(path)) {
		pr_warn("camera: no %s interconnect: %ld\n", name,
			PTR_ERR(path));
		return NULL;
	}

	return path;
}

uint32_t camlm_bus_register_client(struct msm_bus_scale_pdata *pdata)
{
	struct camlm_bus_client *cl;
	int i, src = -1;

	if (!pdata || !pdata->num_usecases || !pdata->usecase ||
	    !pdata->usecase[0].num_paths)
		return 0;
	src = pdata->usecase[0].vectors[0].src;

	mutex_lock(&camlm_bus_lock);
	for (i = 0; i < CAMLM_BUS_CLIENTS; i++)
		if (!camlm_bus_clients[i].used)
			break;
	if (i == CAMLM_BUS_CLIENTS) {
		mutex_unlock(&camlm_bus_lock);
		pr_err("camera: too many bus clients\n");
		return 0;
	}
	cl = &camlm_bus_clients[i];
	cl->used = true;
	cl->pdata = pdata;
	/* a client without a path still takes its votes, as before */
	cl->path = camlm_bus_get_path(src);
	mutex_unlock(&camlm_bus_lock);

	return i + 1;
}
EXPORT_SYMBOL(camlm_bus_register_client);

int camlm_bus_update_request(uint32_t handle, unsigned int index)
{
	struct camlm_bus_client *cl;
	struct msm_bus_vectors *v;
	int ret = 0;

	if (!handle || handle > CAMLM_BUS_CLIENTS)
		return -EINVAL;
	cl = &camlm_bus_clients[handle - 1];

	mutex_lock(&camlm_bus_lock);
	if (!cl->used || index >= cl->pdata->num_usecases) {
		ret = -EINVAL;
		goto out;
	}
	if (!cl->path || !cl->pdata->usecase[index].num_paths)
		goto out;

	v = &cl->pdata->usecase[index].vectors[0];
	ret = icc_set_bw(cl->path, (u32)min_t(u64, div_u64(v->ab, 1000), U32_MAX),
			 (u32)min_t(u64, div_u64(v->ib, 1000), U32_MAX));
out:
	mutex_unlock(&camlm_bus_lock);
	return ret;
}
EXPORT_SYMBOL(camlm_bus_update_request);

void camlm_bus_unregister_client(uint32_t handle)
{
	struct camlm_bus_client *cl;

	if (!handle || handle > CAMLM_BUS_CLIENTS)
		return;
	cl = &camlm_bus_clients[handle - 1];

	mutex_lock(&camlm_bus_lock);
	if (cl->used) {
		icc_put(cl->path);
		cl->path = NULL;
		cl->pdata = NULL;
		cl->used = false;
	}
	mutex_unlock(&camlm_bus_lock);
}
EXPORT_SYMBOL(camlm_bus_unregister_client);

/*
 * The use cases of qcom,msm-bus,vectors-KBps: num-cases of num-paths
 * vectors of a source, a destination, ab and ib in kB/s.
 */
struct msm_bus_scale_pdata *camlm_bus_cl_get_pdata(struct platform_device *pdev)
{
	struct device_node *np = pdev->dev.of_node;
	struct msm_bus_scale_pdata *pdata;
	struct msm_bus_vectors *vectors;
	struct msm_bus_paths *paths;
	u32 cases, npaths, *vals;
	int i, j, n;

	if (of_property_read_u32(np, "qcom,msm-bus,num-cases", &cases) ||
	    of_property_read_u32(np, "qcom,msm-bus,num-paths", &npaths) ||
	    !cases || !npaths)
		return NULL;

	n = of_property_count_u32_elems(np, "qcom,msm-bus,vectors-KBps");
	if (n != cases * npaths * 4)
		return NULL;

	pdata = devm_kzalloc(&pdev->dev, sizeof(*pdata), GFP_KERNEL);
	paths = devm_kcalloc(&pdev->dev, cases, sizeof(*paths), GFP_KERNEL);
	vectors = devm_kcalloc(&pdev->dev, cases * npaths, sizeof(*vectors),
			       GFP_KERNEL);
	vals = kcalloc(n, sizeof(*vals), GFP_KERNEL);
	if (!pdata || !paths || !vectors || !vals)
		goto err;

	if (of_property_read_u32_array(np, "qcom,msm-bus,vectors-KBps",
				       vals, n))
		goto err;

	for (i = 0; i < cases; i++) {
		paths[i].num_paths = npaths;
		paths[i].vectors = &vectors[i * npaths];
		for (j = 0; j < npaths; j++) {
			u32 *e = &vals[(i * npaths + j) * 4];
			struct msm_bus_vectors *v = &paths[i].vectors[j];

			v->src = e[0];
			v->dst = e[1];
			v->ab = (u64)e[2] * 1000;
			v->ib = (u64)e[3] * 1000;
		}
	}
	kfree(vals);

	pdata->usecase = paths;
	pdata->num_usecases = cases;
	of_property_read_string(np, "qcom,msm-bus,name", &pdata->name);
	if (!pdata->name)
		pdata->name = dev_name(&pdev->dev);

	return pdata;
err:
	kfree(vals);
	return NULL;
}
EXPORT_SYMBOL(camlm_bus_cl_get_pdata);
