
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <attributes.h>
#include <kernel/syscall.h>
#include <kernel/fs/vfs.h>
#include <kernel/fs/nop.h>
#include <kernel/fs/fileptr.h>
#include <kernel/mm/kmalloc.h>
#include <kernel/net/if.h>
#include <kernel/net/packet.h>
#include <kernel/net/socket.h>
#include <kernel/net/protocol.h>
#include <kernel/proc/scheduler.h>


struct sock_vnode {
	struct vnode vn;
	struct socket sock;
};


struct vfile_ops sock_vfile_ops = {
	nop_open,
	net_socket_close,
	net_socket_read,
	net_socket_write,
	net_socket_ioctl,
	net_socket_poll,
	nop_seek,
	nop_readdir,
};

struct vnode_ops sock_vnode_ops = {
	&sock_vfile_ops,
	nop_create,
	nop_mknod,
	nop_lookup,
	nop_link,
	nop_unlink,
	nop_rename,
	nop_truncate,
	nop_update,
	net_socket_unref_vnode,
};


int net_socket_create(int domain, int type, int protocol, uid_t uid, struct vfile **file)
{
	struct protocol *proto;
	struct sock_vnode *vnode;

	proto = net_get_protocol(domain, type, protocol);
	if (!proto) {
		return -EAFNOSUPPORT;
	}

	vnode = kmalloc(sizeof(struct sock_vnode));
	if (!vnode) {
		return -ENOMEM;
	}
	vfs_init_vnode(&vnode->vn, &sock_vnode_ops, NULL, S_IFSOCK | 0600, 1, uid, 0, 0, 0, 0, 0, 0, 0);

	*file = new_fileptr(&vnode->vn, 0);
	if (!*file) {
		kmfree(vnode);
		return -ENFILE;
	}

	vnode->sock.domain = (uint8_t) domain;
	vnode->sock.type = (uint8_t) type;
	vnode->sock.wait_events = 0;

	vnode->sock.proto = proto;
	vnode->sock.ep = NULL;

	return 0;
}

int net_socket_unref_vnode(struct vnode *vnode)
{
	struct socket *sock = SOCKET(vnode);

	if (sock->ep) {
		net_destroy_endpoint(sock->ep);
		sock->ep = NULL;
	}

	kmfree(vnode);
	return 0;
}

int net_socket_close(struct vfile *file)
{
	struct socket *sock = SOCKET(file->vnode);

	if (sock->ep) {
		net_destroy_endpoint(sock->ep);
		sock->ep = NULL;
	}

	return 0;
}

int net_socket_bind(struct vfile *file, const struct sockaddr *addr, socklen_t len)
{
	struct socket *sock = SOCKET(file->vnode);

	if (!addr || addr->sa_family != sock->domain) {
		return -EAFNOSUPPORT;
	}
	if (sock->ep) {
		return -EISCONN;
	}

	return net_create_endpoint(sock->proto, sock, addr, len, &sock->ep);
}

int net_socket_connect(struct vfile *file, const struct sockaddr *addr, socklen_t len)
{
	int result;
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		int error = net_create_endpoint(sock->proto, sock, NULL, 0, &sock->ep);
		if (error) {
			return error;
		}
	}

	if (!sock->ep->ops->connect) {
		// TODO should you free the endpoint here?  It will still be freed when the socket is closed
		return -EAFNOSUPPORT;
	}

	result = sock->ep->ops->connect(sock->ep, addr, len);
	if (result == -EWOULDBLOCK) {
		suspend_current_syscall(VFS_POLL_READ);
		return 0;
	}
	return result;
}

int net_socket_listen(struct vfile *file, int n)
{
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->listen) {
		return -EAFNOSUPPORT;
	}
	return sock->ep->ops->listen(sock->ep, n);
}

int net_socket_accept(struct vfile *file, struct sockaddr *addr, socklen_t *addr_len, uid_t uid, struct vfile **result)
{
	int error;
	struct endpoint *ep;
	struct vfile *newfile;
	struct socket *client;
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->accept) {
		return -EAFNOSUPPORT;
	}

	error = sock->ep->ops->accept(sock->ep, addr, addr_len, &ep);
	if (error == -EWOULDBLOCK) {
		// Set the result so that the fd is set to NULL on exit,
		// since we're returning 0 here
		*result = NULL;
		suspend_current_syscall(VFS_POLL_READ);
		return 0;
	} else if (error) {
		return error;
	}

	error = net_socket_create(sock->domain, sock->type, sock->proto->protocol, uid, &newfile);
	if (error) {
		return error;
	}

	client = SOCKET(newfile->vnode);
	client->ep = ep;
	ep->sock = client;

	*result = newfile;
	return 0;
}

int net_socket_shutdown(struct vfile *file, int how)
{
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (how != SHUT_RD && how != SHUT_WR && how != SHUT_RDWR) {
		return -EINVAL;
	}
	if (!sock->ep->ops->shutdown) {
		return 0;
	}

	return sock->ep->ops->shutdown(sock->ep, how);
}

ssize_t net_socket_read(struct vfile *file, struct iovec_iter *iter)
{
	if (!S_ISSOCK(file->vnode->mode)) {
		return -EBADF;
	}
	return net_socket_recv(file, iter, 0);
}

ssize_t net_socket_write(struct vfile *file, struct iovec_iter *iter)
{
	if (!S_ISSOCK(file->vnode->mode)) {
		return -EBADF;
	}
	return net_socket_send(file, iter, 0);
}

ssize_t net_socket_send(struct vfile *file, struct iovec_iter *iter, __unused int flags)
{
	int result;
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->send) {
		return -EAFNOSUPPORT;
	}

	result = sock->ep->ops->send(sock->ep, iter);
	if (result == -EWOULDBLOCK) {
		suspend_current_syscall(VFS_POLL_WRITE);
		return 0;
	}
	return result;
}

ssize_t net_socket_recv(struct vfile *file, struct iovec_iter *iter, __unused int flags)
{
	int result;
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->recv) {
		return -EAFNOSUPPORT;
	}

	result = sock->ep->ops->recv(sock->ep, iter);
	if (result == -EWOULDBLOCK) {
		suspend_current_syscall(VFS_POLL_READ);
		return 0;
	}

	return result;
}

ssize_t net_socket_sendto(struct vfile *file, struct iovec_iter *iter, __unused int flags, const struct sockaddr *addr, socklen_t addr_len)
{
	struct socket *sock = SOCKET(file->vnode);

	if (addr->sa_family != sock->domain) {
		return -EINVAL;
	}

	// If no endpoint is open, then create an ephemeral endpoint
	if (!sock->ep) {
		int error = net_create_endpoint(sock->proto, sock, NULL, 0, &sock->ep);
		if (error) {
			return error;
		}
	}

	if (!sock->ep->ops->send_to) {
		return -EAFNOSUPPORT;
	}

	return sock->ep->ops->send_to(sock->ep, iter, addr, addr_len);
}

ssize_t net_socket_recvfrom(struct vfile *file, struct iovec_iter *iter, __unused int flags, struct sockaddr *addr, socklen_t *addr_len)
{
	int result;
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->recv_from) {
		return -EAFNOSUPPORT;
	}

	result = sock->ep->ops->recv_from(sock->ep, iter, addr, addr_len);
	if (result == -EWOULDBLOCK) {
		suspend_current_syscall(VFS_POLL_READ);
		return 0;
	}
	return result;
}

int net_socket_wakeup(struct socket *sock, int events)
{
	struct vnode *vnode = (struct vnode *) (((char *) sock) - sizeof(struct vnode));
	resume_blocked_procs(events, vnode, 0);
	return 0;
}

int net_socket_ioctl(struct vfile *file, unsigned int request, struct iovec_iter *iter, uid_t uid)
{
	int error;
	//struct socket *sock = SOCKET(file->vnode);

	if (!S_ISSOCK(file->vnode->mode)) {
		return -EBADF;
	}

	switch (request) {

		default: {
			struct ifreq ifreq;
			memcpy_out_of_iter(iter, &ifreq, sizeof(struct ifreq));
			error = net_if_ioctl(request, &ifreq, uid);
			memcpy_into_iter(iter, &ifreq, sizeof(struct ifreq));
			return error;
		}
	}
	return 0;
}

int net_socket_poll(struct vfile *file, int events)
{
	struct socket *sock = SOCKET(file->vnode);

	if (!S_ISSOCK(file->vnode->mode)) {
		return -EBADF;
	}
	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->poll) {
		return -EAFNOSUPPORT;
	}
	return sock->ep->ops->poll(sock->ep, events);
}

int net_socket_get_options(struct vfile *file, int level, int optname, void *optval, socklen_t *optlen)
{
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->get_options) {
		return -EAFNOSUPPORT;
	}
	return sock->ep->ops->get_options(sock->ep, level, optname, optval, optlen);
}

int net_socket_set_options(struct vfile *file, int level, int optname, const void *optval, socklen_t optlen)
{
	struct socket *sock = SOCKET(file->vnode);

	if (!sock->ep) {
		return -ENOTCONN;
	}
	if (!sock->ep->ops->set_options) {
		return -EAFNOSUPPORT;
	}
	return sock->ep->ops->set_options(sock->ep, level, optname, optval, optlen);
}

