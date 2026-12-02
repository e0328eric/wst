/* Wayland input-method support for wst through zwp_text_input_v3.
 *
 * GLFW 3.4's Wayland backend does not speak any text-input protocol, so input
 * methods such as fcitx5 or ibus never see a GLFW window. This adapter binds
 * text-input-v3 on the wl_surface GLFW already owns. The client library is the
 * one GLFW loaded; it is reached through dlopen so the build needs no Wayland
 * headers, and the protocol tables below replace wayland-scanner output.
 *
 * Committed text is passed to the character callback Gui installed on the
 * GLFW window, so it joins Gui's ordered input stream exactly like typed text.
 * The preedit (text still being composed) is kept for wst to draw. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <locale.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct wl_proxy;
struct wl_display;
struct wl_event_queue;
struct wl_interface;
struct wl_message {
    const char *name;
    const char *signature;
    const struct wl_interface **types;
};
struct wl_interface {
    const char *name;
    int version;
    int method_count;
    const struct wl_message *methods;
    int event_count;
    const struct wl_message *events;
};

typedef struct GLFWwindow GLFWwindow;
typedef void (*GLFWcharfun)(GLFWwindow *window, unsigned int codepoint);
extern int glfwGetPlatform(void);
extern struct wl_display *glfwGetWaylandDisplay(void);
extern struct wl_proxy *glfwGetWaylandWindow(GLFWwindow *window);
extern GLFWcharfun glfwSetCharCallback(GLFWwindow *window, GLFWcharfun callback);
#define GLFW_PLATFORM_WAYLAND 0x00060003

static struct {
    struct wl_proxy *(*marshal_flags)(struct wl_proxy *, uint32_t, const struct wl_interface *, uint32_t, uint32_t, ...);
    int (*add_listener)(struct wl_proxy *, void (**)(void), void *);
    void (*destroy)(struct wl_proxy *);
    void *(*create_wrapper)(void *);
    void (*wrapper_destroy)(void *);
    void (*set_queue)(struct wl_proxy *, struct wl_event_queue *);
    struct wl_event_queue *(*create_queue)(struct wl_display *);
    void (*queue_destroy)(struct wl_event_queue *);
    int (*roundtrip_queue)(struct wl_display *, struct wl_event_queue *);
    int (*flush)(struct wl_display *);
    uint32_t (*get_version)(struct wl_proxy *);
    const struct wl_interface *registry_interface;
    const struct wl_interface *seat_interface;
    const struct wl_interface *surface_interface;
    bool loaded;
} wl;

static bool load_wayland(void) {
    if(wl.loaded) return true;
    /* GLFW already loaded this library; RTLD_NOLOAD reuses that instance. */
    void *library=dlopen("libwayland-client.so.0",RTLD_LAZY|RTLD_NOLOAD);
    if(!library) library=dlopen("libwayland-client.so.0",RTLD_LAZY);
    if(!library) return false;
#define WL_SYMBOL(field,name) do { *(void **)&wl.field=dlsym(library,name); if(!wl.field) return false; } while(0)
    WL_SYMBOL(marshal_flags,"wl_proxy_marshal_flags");
    WL_SYMBOL(add_listener,"wl_proxy_add_listener");
    WL_SYMBOL(destroy,"wl_proxy_destroy");
    WL_SYMBOL(create_wrapper,"wl_proxy_create_wrapper");
    WL_SYMBOL(wrapper_destroy,"wl_proxy_wrapper_destroy");
    WL_SYMBOL(set_queue,"wl_proxy_set_queue");
    WL_SYMBOL(create_queue,"wl_display_create_queue");
    WL_SYMBOL(queue_destroy,"wl_event_queue_destroy");
    WL_SYMBOL(roundtrip_queue,"wl_display_roundtrip_queue");
    WL_SYMBOL(flush,"wl_display_flush");
    WL_SYMBOL(get_version,"wl_proxy_get_version");
    WL_SYMBOL(registry_interface,"wl_registry_interface");
    WL_SYMBOL(seat_interface,"wl_seat_interface");
    WL_SYMBOL(surface_interface,"wl_surface_interface");
#undef WL_SYMBOL
    wl.loaded=true;
    return true;
}

/* text-input-unstable-v3, version 1. Object types are filled at runtime
   because the core interfaces live in the dynamically loaded library. */
static const struct wl_interface zwp_text_input_v3_interface;
static const struct wl_interface *manager_types[2];
static const struct wl_interface *surface_types[1];
static const struct wl_interface *no_types[4];
static const struct wl_message manager_requests[]={
    {"destroy","",no_types},
    {"get_text_input","no",manager_types},
};
static const struct wl_interface zwp_text_input_manager_v3_interface={
    "zwp_text_input_manager_v3",1,2,manager_requests,0,NULL
};
static const struct wl_message text_input_requests[]={
    {"destroy","",no_types},
    {"enable","",no_types},
    {"disable","",no_types},
    {"set_surrounding_text","sii",no_types},
    {"set_text_change_cause","u",no_types},
    {"set_content_type","uu",no_types},
    {"set_cursor_rectangle","iiii",no_types},
    {"commit","",no_types},
};
static const struct wl_message text_input_events[]={
    {"enter","o",surface_types},
    {"leave","o",surface_types},
    {"preedit_string","?sii",no_types},
    {"commit_string","?s",no_types},
    {"delete_surrounding_text","uu",no_types},
    {"done","u",no_types},
};
static const struct wl_interface zwp_text_input_v3_interface={
    "zwp_text_input_v3",1,8,text_input_requests,6,text_input_events
};
enum {
    TEXT_INPUT_DESTROY=0,TEXT_INPUT_ENABLE=1,TEXT_INPUT_DISABLE=2,
    TEXT_INPUT_SET_CONTENT_TYPE=5,TEXT_INPUT_SET_CURSOR_RECTANGLE=6,TEXT_INPUT_COMMIT=7
};
#define CONTENT_HINT_NONE 0
#define CONTENT_PURPOSE_TERMINAL 13
#define PREEDIT_CAPACITY 512

static struct {
    GLFWwindow *window;
    struct wl_display *display;
    struct wl_proxy *surface;
    struct wl_proxy *seat;
    struct wl_proxy *manager;
    struct wl_proxy *text_input;
    uint32_t seat_name,manager_name;
    bool entered,enabled;
    int32_t cursor[4];
    bool cursor_known;
    char pending_preedit[PREEDIT_CAPACITY];
    bool pending_preedit_set;
    char *pending_commit;
    char preedit[PREEDIT_CAPACITY];
    int32_t preedit_cursor;
} ime;

static void registry_global(void *data,struct wl_proxy *registry,uint32_t name,const char *interface,uint32_t version) {
    (void)data;
    if(!strcmp(interface,"wl_seat") && !ime.seat) {
        ime.seat=wl.marshal_flags(registry,0,wl.seat_interface,1,0,name,interface,1u,NULL);
        ime.seat_name=name;
    } else if(!strcmp(interface,"zwp_text_input_manager_v3") && !ime.manager && version>=1) {
        ime.manager=wl.marshal_flags(registry,0,&zwp_text_input_manager_v3_interface,1,0,name,interface,1u,NULL);
        ime.manager_name=name;
    }
}
static void registry_global_remove(void *data,struct wl_proxy *registry,uint32_t name) {
    (void)data;(void)registry;(void)name;
}
static void (*registry_listener[])(void)={
    (void (*)(void))registry_global,
    (void (*)(void))registry_global_remove,
};

static void send(uint32_t opcode) {
    wl.marshal_flags(ime.text_input,opcode,NULL,wl.get_version(ime.text_input),0);
}
static void send_cursor(void) {
    if(!ime.cursor_known) return;
    wl.marshal_flags(ime.text_input,TEXT_INPUT_SET_CURSOR_RECTANGLE,NULL,wl.get_version(ime.text_input),0,
        ime.cursor[0],ime.cursor[1],ime.cursor[2],ime.cursor[3]);
}
static void enable(void) {
    send(TEXT_INPUT_ENABLE);
    wl.marshal_flags(ime.text_input,TEXT_INPUT_SET_CONTENT_TYPE,NULL,wl.get_version(ime.text_input),0,
        (uint32_t)CONTENT_HINT_NONE,(uint32_t)CONTENT_PURPOSE_TERMINAL);
    send_cursor();
    send(TEXT_INPUT_COMMIT);
    ime.enabled=true;
}
static void clear_preedit(void) {
    ime.preedit[0]=0;ime.preedit_cursor=0;
    ime.pending_preedit[0]=0;ime.pending_preedit_set=false;
    free(ime.pending_commit);ime.pending_commit=NULL;
}

static void text_input_enter(void *data,struct wl_proxy *text_input,struct wl_proxy *surface) {
    (void)data;(void)text_input;
    if(surface!=ime.surface) return;
    ime.entered=true;
    enable();
}
static void text_input_leave(void *data,struct wl_proxy *text_input,struct wl_proxy *surface) {
    (void)data;(void)text_input;
    if(surface!=ime.surface) return;
    ime.entered=false;
    if(ime.enabled) {send(TEXT_INPUT_DISABLE);send(TEXT_INPUT_COMMIT);}
    ime.enabled=false;
    clear_preedit();
}
static void text_input_preedit(void *data,struct wl_proxy *text_input,const char *text,int32_t begin,int32_t end) {
    (void)data;(void)text_input;(void)end;
    size_t length=text?strlen(text):0;
    if(length>=PREEDIT_CAPACITY) length=0;
    memcpy(ime.pending_preedit,text?text:"",length);ime.pending_preedit[length]=0;
    ime.preedit_cursor=begin<0?-1:begin;
    ime.pending_preedit_set=true;
}
static void text_input_commit(void *data,struct wl_proxy *text_input,const char *text) {
    (void)data;(void)text_input;
    free(ime.pending_commit);ime.pending_commit=text?strdup(text):NULL;
}
static void text_input_delete(void *data,struct wl_proxy *text_input,uint32_t before,uint32_t after) {
    /* A terminal has no surrounding text to offer, so there is none to delete. */
    (void)data;(void)text_input;(void)before;(void)after;
}
/* Decodes UTF-8 into scalars and returns how many were written. */
static int32_t decode(const char *text,uint32_t *out,int32_t capacity) {
    const unsigned char *s=(const unsigned char *)text;int32_t written=0;
    while(*s && written<capacity) {
        uint32_t c=*s++,scalar=c;int count=0;
        if(c<0x80) count=0;
        else if((c&0xe0)==0xc0) {scalar=c&0x1f;count=1;}
        else if((c&0xf0)==0xe0) {scalar=c&0x0f;count=2;}
        else if((c&0xf8)==0xf0) {scalar=c&0x07;count=3;}
        else continue;
        bool valid=true;
        for(int n=0;n<count;++n) {
            if((*s&0xc0)!=0x80) {valid=false;break;}
            scalar=(scalar<<6)|(*s++&0x3f);
        }
        if(valid && scalar && scalar<=0x10ffff && !(scalar>=0xd800 && scalar<=0xdfff)) out[written++]=scalar;
    }
    return written;
}
static void deliver(const char *text) {
    GLFWcharfun character=glfwSetCharCallback(ime.window,NULL);
    glfwSetCharCallback(ime.window,character);
    if(!character) return;
    uint32_t scalars[256];
    while(*text) {
        /* Decode in chunks, stopping at a character boundary. */
        size_t length=strlen(text),take=length;
        if(take>sizeof(scalars)) {take=sizeof(scalars);while(take>0 && (((const unsigned char *)text)[take]&0xc0)==0x80) --take;}
        char chunk[sizeof(scalars)+1];memcpy(chunk,text,take);chunk[take]=0;
        int32_t count=decode(chunk,scalars,(int32_t)(sizeof(scalars)/sizeof(*scalars)));
        for(int32_t i=0;i<count;++i) character(ime.window,scalars[i]);
        text+=take;
    }
}
static void text_input_done(void *data,struct wl_proxy *text_input,uint32_t serial) {
    (void)data;(void)text_input;(void)serial;
    /* Apply in protocol order: the old preedit goes away, text is committed,
       then the new preedit appears. */
    char *commit=ime.pending_commit;ime.pending_commit=NULL;
    const char *next=ime.pending_preedit_set?ime.pending_preedit:"";
    memcpy(ime.preedit,next,strlen(next)+1);
    if(!ime.pending_preedit_set) ime.preedit_cursor=0;
    ime.pending_preedit[0]=0;ime.pending_preedit_set=false;
    if(commit) {deliver(commit);free(commit);}
}
static void (*text_input_listener[])(void)={
    (void (*)(void))text_input_enter,
    (void (*)(void))text_input_leave,
    (void (*)(void))text_input_preedit,
    (void (*)(void))text_input_commit,
    (void (*)(void))text_input_delete,
    (void (*)(void))text_input_done,
};

void wst_ime_close(void) {
    if(ime.text_input) {
        if(ime.enabled) {send(TEXT_INPUT_DISABLE);send(TEXT_INPUT_COMMIT);}
        send(TEXT_INPUT_DESTROY);
        wl.destroy(ime.text_input);
    }
    if(ime.manager) {wl.marshal_flags(ime.manager,0,NULL,1,0);wl.destroy(ime.manager);}
    if(ime.seat) wl.destroy(ime.seat);
    if(ime.display) wl.flush(ime.display);
    free(ime.pending_commit);
    memset(&ime,0,sizeof(ime));
}

/* GLFW's X11 backend opens XIM (fcitx5, ibus) only under a locale that X
   supports, and it must be selected before glfwInit. Only character
   classification follows the environment; numeric formatting stays "C". */
__attribute__((constructor)) static void select_character_locale(void) {
    setlocale(LC_CTYPE,"");
}

/* Returns 1 when text-input-v3 is active, 0 when the window does not use
   Wayland or the compositor lacks the protocol. */
int32_t wst_ime_open(GLFWwindow *window) {
    wst_ime_close();
    if(!window || glfwGetPlatform()!=GLFW_PLATFORM_WAYLAND || !load_wayland()) return 0;
    struct wl_display *display=glfwGetWaylandDisplay();
    struct wl_proxy *surface=glfwGetWaylandWindow(window);
    if(!display || !surface) return 0;
    manager_types[0]=&zwp_text_input_v3_interface;
    manager_types[1]=wl.seat_interface;
    surface_types[0]=wl.surface_interface;

    /* Discover globals on a private queue so GLFW's events are not dispatched here. */
    struct wl_event_queue *queue=wl.create_queue(display);
    if(!queue) return 0;
    struct wl_proxy *wrapper=wl.create_wrapper(display);
    if(!wrapper) {wl.queue_destroy(queue);return 0;}
    wl.set_queue(wrapper,queue);
    struct wl_proxy *registry=wl.marshal_flags(wrapper,1,wl.registry_interface,1,0,NULL);
    wl.wrapper_destroy(wrapper);
    if(!registry) {wl.queue_destroy(queue);return 0;}
    ime.display=display;
    wl.add_listener(registry,registry_listener,NULL);
    wl.roundtrip_queue(display,queue);
    /* A second round trip drains events for the objects bound above. */
    wl.roundtrip_queue(display,queue);
    wl.destroy(registry);
    if(ime.seat) wl.set_queue(ime.seat,NULL);
    if(ime.manager) wl.set_queue(ime.manager,NULL);
    wl.queue_destroy(queue);
    if(!ime.seat || !ime.manager) {wst_ime_close();return 0;}

    ime.window=window;
    ime.surface=surface;
    ime.text_input=wl.marshal_flags(ime.manager,1,&zwp_text_input_v3_interface,1,0,NULL,ime.seat);
    if(!ime.text_input) {wst_ime_close();return 0;}
    wl.add_listener(ime.text_input,text_input_listener,NULL);
    wl.flush(display);
    return 1;
}

/* Surface-local logical rectangle of the text cursor, for candidate windows. */
void wst_ime_set_cursor(int32_t x,int32_t y,int32_t width,int32_t height) {
    if(width<1) width=1;
    if(height<1) height=1;
    if(ime.cursor_known && ime.cursor[0]==x && ime.cursor[1]==y && ime.cursor[2]==width && ime.cursor[3]==height) return;
    ime.cursor[0]=x;ime.cursor[1]=y;ime.cursor[2]=width;ime.cursor[3]=height;ime.cursor_known=true;
    if(!ime.text_input || !ime.enabled) return;
    send_cursor();
    send(TEXT_INPUT_COMMIT);
}

/* Writes the preedit as Unicode scalars and returns how many were written. */
int32_t wst_ime_preedit(uint32_t *buffer,int32_t capacity) {
    if(!buffer || capacity<=0) return 0;
    return decode(ime.preedit,buffer,capacity);
}
