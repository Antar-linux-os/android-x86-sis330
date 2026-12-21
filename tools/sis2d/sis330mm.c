/* sis330mm - minimal mmap window onto a SiS 330 (Xabre) BAR1 and VRAM.
 * For the 2D probe when /dev/mem is not usable.
 * mmap offset 0x00000000..0x0000ffff -> MMIO registers (BAR1)
 * mmap offset 0x10000000..           -> VRAM (BAR0)
 * read() returns "mmio_phys vram_phys vram_len".
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/pci.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/io.h>
#include <linux/uaccess.h>

#define SIS330_VENDOR 0x1039
#define SIS330_DEVICE 0x0330
#define VRAM_WINDOW   0x10000000UL

static phys_addr_t mmio_phys, vram_phys;
static resource_size_t mmio_len, vram_len;

static int sis330_open(struct inode *i, struct file *f) { return 0; }

static ssize_t sis330_read(struct file *f, char __user *buf, size_t n, loff_t *ppos)
{
	char tmp[128];
	int l;
	if (*ppos) return 0;
	l = scnprintf(tmp, sizeof(tmp), "%pa %pa %llu\n", &mmio_phys, &vram_phys, (unsigned long long)vram_len);
	if (n > l) n = l;
	if (copy_to_user(buf, tmp, n)) return -EFAULT;
	*ppos += n;
	return n;
}

static int sis330_mmap(struct file *f, struct vm_area_struct *vma)
{
	unsigned long off = vma->vm_pgoff << PAGE_SHIFT;
	unsigned long size = vma->vm_end - vma->vm_start;
	phys_addr_t pa;

	if (off < VRAM_WINDOW) {
		if (off >= mmio_len || size > mmio_len - off) return -EINVAL;
		pa = mmio_phys + off;
	} else {
		unsigned long o = off - VRAM_WINDOW;
		if (o >= vram_len || size > vram_len - o) return -EINVAL;
		pa = vram_phys + o;
	}
	vma->vm_page_prot = pgprot_noncached(vma->vm_page_prot);
	return remap_pfn_range(vma, vma->vm_start, pa >> PAGE_SHIFT, size, vma->vm_page_prot);
}

static const struct file_operations sis330_fops = {
	.owner = THIS_MODULE,
	.open = sis330_open,
	.read = sis330_read,
	.mmap = sis330_mmap,
};

static struct miscdevice sis330_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "sis330",
	.fops = &sis330_fops,
	.mode = 0666,
};

static int sis330_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	int ret;

	ret = pci_enable_device(pdev);
	if (ret) { dev_err(&pdev->dev, "pci_enable_device failed\n"); return ret; }

	mmio_phys = pci_resource_start(pdev, 1);
	mmio_len  = pci_resource_len(pdev, 1);
	vram_phys = pci_resource_start(pdev, 0);
	vram_len  = pci_resource_len(pdev, 0);
	if (!mmio_phys || !mmio_len || !vram_phys || !vram_len) {
		dev_err(&pdev->dev, "missing BAR (mmio %pa/%llu vram %pa/%llu)\n",
			&mmio_phys, (unsigned long long)mmio_len, &vram_phys, (unsigned long long)vram_len);
		return -ENODEV;
	}
	if (vram_len > (64ULL << 20)) vram_len = 64ULL << 20;

	ret = misc_register(&sis330_dev);
	if (ret) { dev_err(&pdev->dev, "misc_register failed\n"); return ret; }

	dev_info(&pdev->dev, "sis330mm: mmio %pa (%llu KB) vram %pa (%llu KB)\n",
		 &mmio_phys, (unsigned long long)(mmio_len >> 10),
		 &vram_phys, (unsigned long long)(vram_len >> 10));
	return 0;
}

static void sis330_remove(struct pci_dev *pdev)
{
	misc_deregister(&sis330_dev);
}

static const struct pci_device_id sis330_ids[] = {
	{ PCI_DEVICE(SIS330_VENDOR, SIS330_DEVICE) },
	{ 0 }
};
MODULE_DEVICE_TABLE(pci, sis330_ids);

static struct pci_driver sis330_driver = {
	.name = "sis330mm",
	.id_table = sis330_ids,
	.probe = sis330_probe,
	.remove = sis330_remove,
};
module_pci_driver(sis330_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("SiS 330 Xabre BAR1/VRAM mmap window");
