#ifndef FREAX_FS_H
#define FREAX_FS_H

#include <freax/types.h>
#include <uapi/freax/syscall.h>

/* 契约（文件系统 API）：路径为以 / 开头的绝对路径，内部分量中的 . 与 .. 会被折叠；
 * open flags 支持 0 读、1 写、0x10 读写（FS_O_RDWR）以及 CREAT/TRUNC/EXCL 组合；
 * type 0 为普通文件、1 为目录；
 * 所有返回 int 的调用以 >=0 表示成功、负 errno 表示失败，read/write 返回字节数。
 */
#define FS_O_RDONLY 0
#define FS_O_WRONLY 1
#define FS_O_CREAT  2
#define FS_O_TRUNC  4
#define FS_O_EXCL   8
#define FS_O_RDWR   16

#define FS_O_NONBLOCK 0x800

#define FS_TYPE_FILE 0
#define FS_TYPE_DIR  1
#define FS_TYPE_SYMLINK 2

#define FS_MAX_FDS 1024

struct fx_fpos;

struct freax_fd {
    void *inode;
    void *vnode;
    void *pipe;
    void *ipc;
    struct fx_fpos *fpos;
    int flags;
    u32 ipc_type;
    u32 status;
    u8 used;
    u8 policy_protected;
    u8 unlink_on_close;
    u8 cloexec;
    u8 append;
    char path[256];
};

#define FS_NAME_MAX 128
#define FS_PATH_MAX 256
#define FS_FILE_MAX (1024ull * 1024 * 1024)

void fs_init(void);
int ext2_mount_scan(void);
int ext2_mount_home(void);
void proc_init(void);
void sysfs_init(void);
int ext2_read_root(void);
int ext2_register_vfs(const char *mountpoint);
int ramfs_register_vfs(void);
int ramfs_mount_at(const char *path, u32 mode);
int ext2_mount_dev(const char *name, const char *mountpoint);
int ext2_umount(const char *mountpoint);
int fat32_mount_scan(void);
int fat32_mount_dev(const char *name, const char *mountpoint);
int fat32_umount(const char *mountpoint);
int iso9660_mount_scan(void);
int iso9660_mount_dev(const char *name, const char *mountpoint);
int iso9660_umount(const char *mountpoint);
int exfat_mount_scan(void);
int exfat_mount_dev(const char *name, const char *mountpoint);
int exfat_umount(const char *mountpoint);
int ntfs_mount_scan(void);
int ntfs_mount_dev(const char *name, const char *mountpoint);
int ext4_mount_dev_at(const char *name, u64 base_lba, const char *mountpoint);
int ext4_mount_dev_ro_at(const char *name, u64 base_lba, const char *mountpoint);
int ext4_mount_dev(const char *name, const char *mountpoint);
int ext4_mount_dev_ro(const char *name, const char *mountpoint);
int ext4_umount(const char *mountpoint);
int ext4_format_dev(const char *name, const char *label);
int ntfs_mount_dev_ro(const char *name, const char *mountpoint);
int ntfs_mount_dev_rw(const char *name, const char *mountpoint);
int ntfs_umount(const char *mountpoint);
int ntfs_format_dev(const char *name, u64 serial);
int f2fs_mount_scan(void);
int f2fs_mount_dev(const char *name, const char *mountpoint);
int devtmpfs_register_vfs(void);
void fxlow_mount_scan(void);
void fxlow_mount_request(void);
void fxlow_mount_poll(void);
void fs_mount_seen_reset(void);
void fs_mount_new_devices(void);
void ata_pio_init(void);
struct fx_pipe;
struct fx_pipe *fx_pipe_create(void);
void fx_pipe_get(struct fx_pipe *p, bool write_end);
void fx_pipe_put(struct fx_pipe *p, bool write_end);
int fx_pipe_read(struct fx_pipe *p, void *buf, usize len, bool nonblock);
int fx_pipe_write(struct fx_pipe *p, const void *buf, usize len, bool nonblock);
int fx_pipe_space(struct fx_pipe *p);
int fx_pipe_pending(struct fx_pipe *p);
struct freax_fd *fs_fd_table_alloc(void);
int fs_fd_alloc_ipc(void *ipc, u32 ipc_type, int flags, int status);
int fs_fd_ipc(int fd, void **obj, u32 *ipc_type, int *status);
int fs_fcntl(int fd, int cmd, long arg);
int fs_fd_get_cloexec(int fd);
void *fs_fd_ident(int fd);
int fs_fd_unix_desc(int fd, char *buf, usize cap);
int fs_fd_has_ipc(void *obj);
int fs_fd_set_cloexec(int fd, int on);
void fs_close_cloexec(void);
int fs_fd_pipe_pending_count(int fd, usize *out);
int fs_fd_path(int fd, char *buf, usize cap);
int fs_fd_is_valid(int fd);
int fs_fd_unlink_on_close(int fd);
void *fs_fd_inode_keep(int fd);
int fs_fd_export(int fd, struct freax_fd **out);
void fs_fd_export_put(struct freax_fd *f);
int fs_fd_install_export(struct freax_fd *f, int cloexec);
int fs_fd_set_append(int fd);
void fs_fd_table_test_fail_next_alloc(void);
bool fs_fd_table_test_failure_pending(void);
void fs_fd_table_free(struct freax_fd *tbl);
void fs_fd_table_get(struct freax_fd *tbl);
void fs_fd_table_put(struct freax_fd *tbl);
int fs_fd_table_copy(struct freax_fd *dst, const struct freax_fd *src);
void fs_fd_table_close_all(struct freax_fd *tbl);
void shell_start(void);
void shell_set_spin(bool on);
int fs_open(const char *path, int flags);
int fs_read(int fd, void *buf, usize len);
int fs_lseek(int fd, long offset, int whence);
int fs_write(int fd, void *buf, usize len);
int fs_close(int fd);
int fs_fsync(int fd);
int fs_rename(const char *oldpath, const char *newpath);
int fs_sync_path(const char *path);
int ramfs_rename(const char *oldpath, const char *newpath);
int ramfs_rmdir(const char *path);
int fs_pipe(int *out);
int fs_dup(int oldfd);
int fs_dup_min(int oldfd, int minfd, int cloexec);
int fs_dup2(int oldfd, int newfd);
int fs_poll(int fd);
int fs_fd_redirected(int fd);
int fs_create(const char *path);
int fs_unlink(const char *path);
int fs_rmdir(const char *path);
int fs_mkdir(const char *path);
int fs_write_small_text(const char *path, const char *text);
int fs_chmod(const char *path, u32 mode);
int fs_chdir(const char *path);
int fs_getcwd(char *buf, usize cap);
int fs_mode(const char *path, u32 *mode);
int fs_readdir(const char *path, u32 index, char *name, usize name_len, u32 *type);
int fs_stat(const char *path, usize *size, u32 *type);
struct freax_stat;
int fs_stat_ex(const char *path, struct freax_stat *out);
int proc_task_nlink(const char *path);
int fs_fd_is_open(int fd);
struct ramfs_inode;
usize ramfs_inode_size(struct ramfs_inode *inode);
struct ramfs_inode *ramfs_resolve(const char *path);
void ramfs_put(struct ramfs_inode *inode);
int ramfs_read_at(struct ramfs_inode *inode, void *buf, usize len, usize pos);
int ramfs_write_at(struct ramfs_inode *inode, const void *buf, usize len, usize pos);
struct page *ramfs_inode_shm_page(struct ramfs_inode *inode, usize index);
int fs_stat_full(const char *path, usize *size, u32 *type, u32 *mode, u32 *uid,
                 u32 *gid);
int fs_exec_check(const char *path);
int fs_chown(const char *path, u32 uid, u32 gid);
int fs_fd_truncate(int fd, usize size);
int fs_truncate(const char *path, usize size);
int fs_access(const char *path, int mode);
int fs_utime(const char *path, u64 atime, u64 mtime);
int overlay_mount(const char *lower, const char *upper, const char *target);
int overlay_umount(const char *target);
int fs_sync_all(void);
int fs_statfs(const char *path, struct freax_statfs *out);
int fs_symlink(const char *target, const char *path);
int fs_readlink(const char *path, char *buf, usize cap);
int fs_link(const char *oldpath, const char *newpath);
int fs_fstatfs(int fd, struct freax_statfs *out);
bool ramfs_is_ramfs_path(const char *path);

#endif
