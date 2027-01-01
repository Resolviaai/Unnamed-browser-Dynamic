#include "policy.hpp"
#include "content_filter.hpp"
#include "shared/tokens.hpp"
#include <gtk/gtk.h>
#include <webkit/webkit.h>
#include <sys/stat.h>
#include <string>
#include <utility>

namespace {
using dynamic_browser::allow_navigation;
namespace tokens = dynamic_browser::tokens;
constexpr auto app_id = "org.dynamicbrowser.Browser";
constexpr auto name = "SAPPION";
// A background view is released only after a continuous idle interval.
constexpr auto idle_sleep_seconds = gint64{600};
constexpr auto sleep_sweep_interval_seconds = guint{60};
struct Browser {
    GtkApplication* app{};
    GtkWindow* window{};
    GtkNotebook* book{};
    GtkWidget *address{}, *back{}, *next{}, *reload{}, *notice{};
    WebKitNetworkSession* session{};
    dynamic_browser::ContentFilter filters;
    GtkWidget* filter_menu{};
    bool isolated{};
    guint sleep_timer{};
    ~Browser() { g_clear_object(&session); }
};
struct Page {
    Browser* browser;
    GtkWidget *root{}, *entry{}, *title{}, *icon{};
    WebKitWebView* web{};
    std::string error;
    gint64 last_active_sec{};
    bool edited{}, submitted{};
    WebKitWebViewSessionState* snapshot{};
    std::string resume_uri;
    // Async WebKit events may outlive the removed notebook entry.
    ~Page() {
        if (snapshot) webkit_web_view_session_state_unref(snapshot);
        if (web) {
            g_signal_handlers_disconnect_by_data(web,this);
            g_object_unref(web);
        }
    }
};
void add_tab(Browser*, const std::string& = {});
Browser* create_window(GtkApplication*, bool, const std::string& = {});

Page* page_of(GtkWidget* child) {
    return child ? static_cast<Page*>(g_object_get_data(G_OBJECT(child), "dynamic-page")) : nullptr;
}
Page* current(Browser* b) {
    return page_of(gtk_notebook_get_nth_page(b->book,gtk_notebook_get_current_page(b->book)));
}
void note(Page* p, const char* message) {
    p->error = message;
    auto b = p->browser;
    if (current(b) == p) {
        gtk_label_set_text(GTK_LABEL(b->notice),message);
        gtk_widget_set_visible(b->notice,!p->error.empty());
    }
}
void refresh(Page* p, bool force = false) {
    auto b = p->browser;
    auto w = p->web;
    const char* title = w ? webkit_web_view_get_title(w) : nullptr;
    gtk_label_set_text(GTK_LABEL(p->title), title && *title ? title : w ? "Loading…" : "New tab");
    if (w) {
        auto icon = webkit_web_view_get_favicon(w);
        if (icon) gtk_image_set_from_paintable(GTK_IMAGE(p->icon), GDK_PAINTABLE(icon));
        else gtk_image_set_from_icon_name(GTK_IMAGE(p->icon), "web-browser-symbolic");
    }
    if (p != current(b)) return;
    const char* uri = w ? webkit_web_view_get_uri(w) : nullptr;
    auto focus = gtk_window_get_focus(b->window);
    if (force || !focus || (focus != b->address && !gtk_widget_is_ancestor(focus,b->address))) {
        gtk_editable_set_text(GTK_EDITABLE(b->address), uri && allow_navigation(uri) ? uri : "");
        gtk_editable_set_position(GTK_EDITABLE(b->address),0);
    }
    gtk_widget_set_sensitive(b->back, w && webkit_web_view_can_go_back(w));
    gtk_widget_set_sensitive(b->next, w && webkit_web_view_can_go_forward(w));
    gtk_widget_set_sensitive(b->reload, w != nullptr);
    const bool busy = w && webkit_web_view_is_loading(w);
    gtk_button_set_icon_name(GTK_BUTTON(b->reload),busy ? "process-stop-symbolic" : "view-refresh-symbolic");
    gtk_widget_set_tooltip_text(b->reload,busy ? "Stop" : "Reload");
    gtk_label_set_text(GTK_LABEL(b->notice),p->error.c_str());
    gtk_widget_set_visible(b->notice,!p->error.empty());
}
gboolean decide(WebKitWebView*, WebKitPolicyDecision* d, WebKitPolicyDecisionType type, Page* p) {
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        if (webkit_response_policy_decision_is_mime_type_supported(WEBKIT_RESPONSE_POLICY_DECISION(d))) return FALSE;
        webkit_policy_decision_ignore(d);
        note(p,"This file type is not supported in this build.");
        return TRUE;
    }
    if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
        auto action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(d));
        const char* uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
        if (uri && allow_navigation(uri)) {
            const char* method = webkit_uri_request_get_http_method(webkit_navigation_action_get_request(action));
            if (method && g_ascii_strcasecmp(method,"GET")) p->submitted = true;
            return FALSE;
        }
    }
    webkit_policy_decision_ignore(d);
    note(p,"Blocked an unsupported destination or pop-up.");
    return TRUE;
}
void update(WebKitWebView*, GParamSpec*, Page* p) { refresh(p); }
void load_changed(WebKitWebView*, WebKitLoadEvent event, Page* p) {
    if (event == WEBKIT_LOAD_STARTED) note(p,"");
    if (event == WEBKIT_LOAD_COMMITTED) p->edited = false;
    refresh(p,event == WEBKIT_LOAD_COMMITTED);
}
gboolean failed(WebKitWebView*, WebKitLoadEvent, const char*, GError* err, Page* p) {
    if (err && g_error_matches(err,WEBKIT_NETWORK_ERROR,WEBKIT_NETWORK_ERROR_CANCELLED)) return TRUE;
    note(p,"This page could not load. Check the address and connection.");
    return TRUE;
}
gboolean deny(WebKitWebView*, WebKitPermissionRequest* request, gpointer) {
    webkit_permission_request_deny(request);
    return TRUE;
}
void ensure_session(Browser* b) {
    if (b->session) return;
    // Until encrypted, restart-persistent profiles pass review, each window
    // keeps its own cookies in memory. Its tabs share only that session.
    b->session = webkit_network_session_new_ephemeral();
    webkit_network_session_set_persistent_credential_storage_enabled(b->session,FALSE);
    webkit_network_session_set_tls_errors_policy(b->session,WEBKIT_TLS_ERRORS_POLICY_FAIL);
    webkit_network_session_set_itp_enabled(b->session,TRUE);
    webkit_website_data_manager_set_favicons_enabled(webkit_network_session_get_website_data_manager(b->session),TRUE);
    g_signal_connect(b->session,"download-started",G_CALLBACK(+[](WebKitNetworkSession*, WebKitDownload* d, gpointer){
        webkit_download_cancel(d);
    }),nullptr);
}
void activate_view(Page* p) {
    if (p->web) return;
    auto b = p->browser;
    ensure_session(b);
    auto web = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,"network-session", b->session,
                                          "user-content-manager",b->filters.manager(),nullptr));
    p->web = WEBKIT_WEB_VIEW(g_object_ref_sink(web));
    auto settings = webkit_web_view_get_settings(web);
    webkit_settings_set_enable_developer_extras(settings,FALSE);
    webkit_settings_set_javascript_can_open_windows_automatically(settings,FALSE);
    webkit_settings_set_javascript_can_access_clipboard(settings,FALSE);
    g_signal_connect(web,"decide-policy",G_CALLBACK(decide),p);
    g_signal_connect(web,"permission-request",G_CALLBACK(deny),nullptr);
    g_signal_connect(web,"load-changed",G_CALLBACK(load_changed),p);
    g_signal_connect(web,"load-failed",G_CALLBACK(failed),p);
    g_signal_connect(web,"web-process-terminated",G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason, Page* page) {
        note(page,"This page stopped unexpectedly. Reload to try again.");
        refresh(page);
    }),p);
    for (auto signal : {"notify::title","notify::favicon","notify::uri","notify::is-loading"})
        g_signal_connect(web,signal,G_CALLBACK(update),p);
    // Do not discard a possible draft. Observe editing gestures without
    // storing keystrokes or injecting script into websites.
    auto keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys,GTK_PHASE_CAPTURE);
    g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType mod, Page* page)->gboolean {
        if ((gdk_keyval_to_unicode(key) && !(mod & (GDK_CONTROL_MASK | GDK_ALT_MASK))) ||
            key == GDK_KEY_Delete || key == GDK_KEY_BackSpace ||
            (mod & GDK_CONTROL_MASK && (gdk_keyval_to_lower(key)==GDK_KEY_v || gdk_keyval_to_lower(key)==GDK_KEY_x)) ||
            (mod & GDK_SHIFT_MASK && key==GDK_KEY_Insert)) page->edited = true;
        return FALSE;
    }),p);
    gtk_widget_add_controller(GTK_WIDGET(web),keys);
    gtk_widget_set_hexpand(GTK_WIDGET(web),TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(web),TRUE);
    gtk_stack_add_named(GTK_STACK(p->root),GTK_WIDGET(web),"web");
    gtk_stack_set_visible_child_name(GTK_STACK(p->root),"web");
}
void navigate(Page* p, const std::string& uri) {
    if (!p || !allow_navigation(uri)) {
        if (p) note(p,"Enter an HTTPS address or a search query.");
        return;
    }
    activate_view(p);
    gtk_widget_grab_focus(GTK_WIDGET(p->web));
    webkit_web_view_load_uri(p->web,uri.c_str());
}
void submit(GtkEntry* e, Browser* b) {
    const std::string_view raw = gtk_editable_get_text(GTK_EDITABLE(e));
    auto uri = dynamic_browser::input_uri(raw);
    const bool secret = uri.empty() && !raw.empty() &&
        (dynamic_browser::url_contains_credentials(raw) || dynamic_browser::sensitive_search(raw));
    if (!uri.empty() || secret) gtk_editable_set_text(GTK_EDITABLE(e),"");
    if (secret) {
        if (auto p = current(b)) note(p,"Blocked a possible credential or token from address submission.");
        return;
    }
    navigate(current(b),uri);
}
GtkWidget* button(const char* icon, const char* label, GCallback cb, gpointer data) {
    auto w = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(w,label);
    gtk_accessible_update_property(GTK_ACCESSIBLE(w), GTK_ACCESSIBLE_PROPERTY_LABEL,label,-1);
    gtk_widget_add_css_class(w,"flat");
    g_signal_connect(w,"clicked",cb,data);
    return w;
}
GtkWidget* field(Browser* b) {
    auto e = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(e),"Search or enter address");
    gtk_entry_set_max_length(GTK_ENTRY(e),8192);
    gtk_entry_set_input_hints(GTK_ENTRY(e),static_cast<GtkInputHints>(GTK_INPUT_HINT_NO_SPELLCHECK | GTK_INPUT_HINT_NO_EMOJI | GTK_INPUT_HINT_PRIVATE));
    g_signal_connect(e,"activate",G_CALLBACK(submit),b);
    return e;
}
void close_tab(Page* p) {
    auto b = p->browser;
    if (gtk_notebook_get_n_pages(b->book) <= 1) { gtk_window_close(b->window); return; }
    int i = gtk_notebook_page_num(b->book,p->root);
    if (i >= 0) gtk_notebook_remove_page(b->book,i);
}
void add_tab(Browser* b, const std::string& uri) {
    auto p = new Page{};
    p->browser = b;
    p->root = gtk_stack_new();
    g_object_set_data_full(G_OBJECT(p->root),"dynamic-page",p,[](gpointer data){delete static_cast<Page*>(data);});
    auto blank = gtk_center_box_new();
    auto box = gtk_box_new(GTK_ORIENTATION_VERTICAL,10);
    gtk_widget_set_valign(box,GTK_ALIGN_CENTER);
    p->entry = field(b);
    gtk_widget_add_css_class(p->entry,"center-search");
    gtk_editable_set_width_chars(GTK_EDITABLE(p->entry),32);
    gtk_widget_set_size_request(p->entry,320,50);
    gtk_box_append(GTK_BOX(box),p->entry);
    auto hint = gtk_label_new(b->isolated ? "Private window" : "Ctrl+T   New tab       Ctrl+L   Address");
    gtk_widget_add_css_class(hint,"dim-label");
    gtk_box_append(GTK_BOX(box),hint);
    gtk_center_box_set_center_widget(GTK_CENTER_BOX(blank),box);
    gtk_stack_add_named(GTK_STACK(p->root),blank,"blank");

    auto tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    p->icon = gtk_image_new_from_icon_name("web-browser-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(p->icon),static_cast<int>(tokens::kMarkSize));
    p->title = gtk_label_new("New tab");
    gtk_label_set_max_width_chars(GTK_LABEL(p->title),20);
    gtk_label_set_ellipsize(GTK_LABEL(p->title),PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(p->title),TRUE);
    gtk_box_append(GTK_BOX(tab),p->icon);
    gtk_box_append(GTK_BOX(tab),p->title);
    gtk_box_append(GTK_BOX(tab),button("window-close-symbolic","Close tab",G_CALLBACK(+[](GtkButton*, Page* page){close_tab(page);}),p));
    const int idx = gtk_notebook_append_page(b->book,p->root,tab);
    gtk_notebook_set_tab_reorderable(b->book,p->root,TRUE);
    gtk_notebook_set_current_page(b->book,idx);
    p->last_active_sec = g_get_monotonic_time() / G_USEC_PER_SEC;
    if (!uri.empty()) navigate(p,uri);
    else gtk_widget_grab_focus(p->entry);
    refresh(p,true);
}
void leaving(GtkNotebook*, GtkWidget*, guint, Browser* b) {
    // Runs before GTK changes the selection. No pointer to a removed tab is retained.
    if (auto old = current(b)) old->last_active_sec = g_get_monotonic_time() / G_USEC_PER_SEC;
}
void switched(GtkNotebook*, GtkWidget* page, guint, Browser*) {
    if (auto p = page_of(page)) {
        if (p->snapshot) {
            activate_view(p);
            webkit_web_view_restore_session_state(p->web,p->snapshot);
            webkit_web_view_session_state_unref(std::exchange(p->snapshot,nullptr));
            auto item = webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(p->web));
            if (item) webkit_web_view_go_to_back_forward_list_item(p->web,item);
            else webkit_web_view_load_uri(p->web,p->resume_uri.c_str());
            p->resume_uri.clear();
        }
        refresh(p,true);
        gtk_widget_grab_focus(p->web ? GTK_WIDGET(p->web) : p->entry);
    }
}
gboolean sleep_sweep(gpointer data) {
    auto b = static_cast<Browser*>(data);
    const auto now = g_get_monotonic_time() / G_USEC_PER_SEC;
    const int n = gtk_notebook_get_n_pages(b->book);
    for (int i = 0; i < n; ++i) {
        auto p = page_of(gtk_notebook_get_nth_page(b->book,i));
        if (!p || !p->web || p == current(b) || p->edited || p->submitted || !p->error.empty() ||
            now - p->last_active_sec < idle_sleep_seconds || webkit_web_view_is_loading(p->web) ||
            webkit_web_view_is_playing_audio(p->web)) continue;
        const char* uri = webkit_web_view_get_uri(p->web);
        if (!uri || !allow_navigation(uri)) continue;
        p->snapshot = webkit_web_view_get_session_state(p->web);
        if (!p->snapshot) continue;
        p->resume_uri = uri;
        // Every page is created independently, never as a related view.
        // Dropping the widget alone leaves WebKit's renderer cached.
        auto old = std::exchange(p->web,nullptr);
        g_signal_handlers_disconnect_by_data(old,p);
        webkit_web_view_terminate_web_process(old);
        gtk_stack_remove(GTK_STACK(p->root),GTK_WIDGET(old));
        g_object_unref(old);
    }
    return G_SOURCE_CONTINUE;
}
void back(GtkButton*,Browser* b) { if (auto p=current(b); p && p->web) webkit_web_view_go_back(p->web); }
void forward(GtkButton*,Browser* b) { if (auto p=current(b); p && p->web) webkit_web_view_go_forward(p->web); }
void reload(GtkButton*,Browser* b) {
    if (auto p=current(b); p && p->web) {
        if (webkit_web_view_is_loading(p->web)) webkit_web_view_stop_loading(p->web);
        else webkit_web_view_reload(p->web);
    }
}
gboolean keys(GtkEventControllerKey*, guint key, guint, GdkModifierType state, Browser* b) {
    auto p = current(b);
    if (!p) return FALSE;
    const auto mod = state & gtk_accelerator_get_default_mod_mask();
    if (mod == GDK_ALT_MASK && key == GDK_KEY_Left) back(nullptr,b);
    else if (mod == GDK_ALT_MASK && key == GDK_KEY_Right) forward(nullptr,b);
    else if (mod == (GDK_CONTROL_MASK|GDK_SHIFT_MASK) && gdk_keyval_to_lower(key)==GDK_KEY_n) create_window(b->app,true);
    else if (!mod && key == GDK_KEY_F5) reload(nullptr,b);
    else if (!mod && key == GDK_KEY_Escape && p->web) {
        if (webkit_web_view_is_loading(p->web)) webkit_web_view_stop_loading(p->web);
        else if (auto focus = gtk_window_get_focus(b->window); !focus || !gtk_widget_is_ancestor(focus,b->address)) return FALSE;
        refresh(p,true);
        gtk_widget_grab_focus(GTK_WIDGET(p->web));
    } else if (mod == GDK_CONTROL_MASK) {
        switch (gdk_keyval_to_lower(key)) {
        case GDK_KEY_l: gtk_widget_grab_focus(b->address); gtk_editable_select_region(GTK_EDITABLE(b->address),0,-1); break;
        case GDK_KEY_t: add_tab(b); break;
        case GDK_KEY_w: close_tab(p); break;
        case GDK_KEY_r: reload(nullptr,b); break;
        case GDK_KEY_Tab: gtk_notebook_set_current_page(b->book,(gtk_notebook_get_current_page(b->book)+1)%gtk_notebook_get_n_pages(b->book)); break;
        default: return FALSE;
        }
    } else return FALSE;
    return TRUE;
}


Browser* create_window(GtkApplication* app, bool isolated, const std::string& uri) {
    auto b = new Browser{};
    b->app = app;
    b->isolated = isolated;
    b->window = GTK_WINDOW(gtk_application_window_new(app));
    g_object_set_data_full(G_OBJECT(b->window),"browser",b,[](gpointer ptr){delete static_cast<Browser*>(ptr);});
    gtk_window_set_title(b->window,isolated ? "Private — SAPPION" : name);
    gtk_window_set_default_size(b->window,1140,760);
    auto column = gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_window_set_child(b->window,column);
    auto bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);
    gtk_widget_add_css_class(bar,"toolbar");
    auto append = [bar](GtkWidget* w){ gtk_box_append(GTK_BOX(bar),w); };
    append(b->back = button("go-previous-symbolic","Back",G_CALLBACK(back),b));
    append(b->next = button("go-next-symbolic","Forward",G_CALLBACK(forward),b));
    append(b->reload = button("view-refresh-symbolic","Reload",G_CALLBACK(reload),b));
    append(b->address = field(b));
    gtk_widget_set_hexpand(b->address,TRUE);
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(b->address),GTK_ENTRY_ICON_PRIMARY,"system-search-symbolic");
    if (isolated) append(gtk_label_new("Private"));
    append(b->filter_menu = b->filters.menu());
    append(button("list-add-symbolic","New tab (Ctrl+T)",G_CALLBACK(+[](GtkButton*,Browser* s){add_tab(s);}),b));
    append(button("channel-secure-symbolic","New private window (Ctrl+Shift+N)",
                  G_CALLBACK(+[](GtkButton*,Browser* s){create_window(s->app,true);}),b));
    gtk_box_append(GTK_BOX(column),bar);
    b->notice = gtk_label_new("");
    gtk_widget_add_css_class(b->notice,"warning");
    gtk_label_set_wrap(GTK_LABEL(b->notice),TRUE);
    gtk_box_append(GTK_BOX(column),b->notice);
    b->book = GTK_NOTEBOOK(gtk_notebook_new());
    gtk_notebook_set_scrollable(b->book,TRUE);
    gtk_notebook_set_show_border(b->book,FALSE);
    gtk_widget_set_vexpand(GTK_WIDGET(b->book),TRUE);
    g_signal_connect(b->book,"switch-page",G_CALLBACK(leaving),b);
    g_signal_connect_after(b->book,"switch-page",G_CALLBACK(switched),b);
    gtk_box_append(GTK_BOX(column),GTK_WIDGET(b->book));
    b->sleep_timer = g_timeout_add_seconds(sleep_sweep_interval_seconds,G_SOURCE_FUNC(sleep_sweep),b);
    g_signal_connect(b->window,"destroy",G_CALLBACK(+[](GtkWindow*, gpointer data){
        auto bb = static_cast<Browser*>(data);
        if (bb->sleep_timer) { g_source_remove(bb->sleep_timer); bb->sleep_timer = 0; }
    }),b);
    auto controller = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(controller,GTK_PHASE_CAPTURE);
    g_signal_connect(controller,"key-pressed",G_CALLBACK(keys),b);
    gtk_widget_add_controller(GTK_WIDGET(b->window),controller);
    add_tab(b,uri);
    gtk_window_present(b->window);
    return b;
}

void style(GtkApplication*, gpointer) {
    auto css = gtk_css_provider_new();
    // Keep platform-independent measurements in shared/tokens.hpp. GTK scales logical pixels.
    auto px = [](float n){return std::to_string(static_cast<int>(n)) + "px";};
    const auto style = ".toolbar {padding:6px " + px(tokens::kSidePadding) + ";}"
        ".toolbar entry {min-height:" + px(tokens::kStripHeight - 12) + "; border-radius:8px;}"
        "notebook > header {padding:2px 6px;} notebook > header tab {padding:2px 8px; min-height:" +
            px(tokens::kTopTabHeight) + ";}"
        "notebook > header tab button {padding:2px; min-width:20px; min-height:20px;}"
        ".center-search {font-size:15.5px; padding:0 18px; border-radius:12px;}"
        ".dim-label {font-size:" + px(tokens::kSmallFontSize) + ";} .warning {padding:6px;}";
#if GTK_CHECK_VERSION(4,12,0)
    gtk_css_provider_load_from_string(css,style.c_str());
#else
    gtk_css_provider_load_from_data(css,style.c_str(),-1);
#endif
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),GTK_STYLE_PROVIDER(css),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}

#ifdef DYNAMIC_BROWSER_SELF_TEST
enum class Step { First, Second, Background, Release, Sleeping, Foreground, Restored };
int test_status = 1;
void smoke(GtkApplication* app,gpointer) {
    auto normal = create_window(app,false);
    auto priv = create_window(app,true);
    auto fail = [app]{g_application_quit(G_APPLICATION(app));};
    if (normal->session || priv->session) return fail();
    add_tab(normal);
    if (normal->session || current(normal)->web || gtk_notebook_get_n_pages(normal->book)!=2) return fail();
    close_tab(current(normal));
    ensure_session(priv);
    ensure_session(normal);
    if (normal->session == priv->session || !webkit_network_session_is_ephemeral(priv->session) ||
        !webkit_network_session_is_ephemeral(normal->session) ||
        webkit_network_session_get_persistent_credential_storage_enabled(normal->session) ||
        webkit_network_session_get_tls_errors_policy(normal->session) != WEBKIT_TLS_ERRORS_POLICY_FAIL) return fail();
    if (!current(normal) || current(normal)->web) return fail();
    normal->filters.test_apply(normal->filter_menu,"tracker.example.org, ads.example.org");
    auto p=current(normal);
    if (!p || gtk_notebook_get_n_pages(normal->book)!=1) return fail();
    activate_view(p);
    if (webkit_web_view_get_network_session(p->web) != normal->session) return fail();
    // Poll across view replacement. The first two pages must be in the
    // restored history and sleeping must never affect the foreground tab.
    g_timeout_add(40,+[](gpointer data)->gboolean {
        auto b = static_cast<Browser*>(data);
        auto tab = page_of(gtk_notebook_get_nth_page(b->book,0));
        auto stop = [b](bool ok, const char* step) {
            if (!ok) g_printerr("Lifecycle failed at %s\n",step);
            test_status = ok ? 0 : 1;
            g_application_quit(G_APPLICATION(b->app));
            return G_SOURCE_REMOVE;
        };
        if (!tab || !tab->error.empty()) return stop(false,"load");
        static Step step = Step::First;
        static gint64 wait_until = 0;
        const auto now = g_get_monotonic_time();
        if (now < wait_until) return G_SOURCE_CONTINUE;
        const bool sample = g_getenv("SAPPION_MEMORY_SAMPLE");
        const std::string origin = g_getenv("SAPPION_TEST_ORIGIN");
        auto ready = [&](Page* page, const char* path) {
            if (!page || !page->web || webkit_web_view_is_loading(page->web)) return false;
            const auto uri = webkit_web_view_get_uri(page->web);
            return uri && origin + path == uri && webkit_web_view_get_title(page->web);
        };
        switch (step) {
        case Step::First:
            if (!ready(tab,"/first")) break;
            navigate(tab,origin+"/second");
            step=Step::Second;
            break;
        case Step::Second:
            if (!ready(tab,"/second")) break;
            tab->last_active_sec -= idle_sleep_seconds + 1;
            sleep_sweep(b);
            if (!tab->web) return stop(false,"foreground");
            add_tab(b);
            sleep_sweep(b);
            if (!tab->web) return stop(false,"grace period");
            navigate(current(b),origin+"/first");
            step=Step::Background;
            break;
        case Step::Background:
            if (!ready(current(b),"/first")) break;
            tab->last_active_sec -= idle_sleep_seconds + 1;
            tab->edited = true;
            sleep_sweep(b);
            if (!tab->web) return stop(false,"draft");
            tab->edited = false;
            tab->submitted = true;
            sleep_sweep(b);
            if (!tab->web) return stop(false,"submission");
            tab->submitted = false;
            if (sample) {
                g_print("live\n");
                wait_until = now + 300000;
            }
            step=Step::Release;
            break;
        case Step::Release:
            sleep_sweep(b);
            if (tab->web || !tab->snapshot || !current(b)->web) return stop(false,"discard");
            if (sample) wait_until = now + 3 * G_USEC_PER_SEC;
            step=Step::Sleeping;
            break;
        case Step::Sleeping:
            if (!current(b)->error.empty() || !ready(current(b),"/first")) return stop(false,"foreground renderer");
            if (sample) {
                g_print("sleeping\n");
                wait_until = now + 300000;
            }
            step=Step::Foreground;
            break;
        case Step::Foreground:
            gtk_notebook_set_current_page(b->book,0);
            if (!tab->web || tab->snapshot) return stop(false,"restore");
            step=Step::Restored;
            break;
        case Step::Restored:
            if (!ready(tab,"/second")) break;
            if (!webkit_web_view_can_go_back(tab->web) ||
                webkit_web_view_get_network_session(tab->web) != b->session) return stop(false,"history");
            close_tab(tab);
            sleep_sweep(b);
            return stop(ready(current(b),"/first") && current(b)->error.empty(),"close");
        }
        return G_SOURCE_CONTINUE;
    },normal);
    g_timeout_add(25,+[](gpointer data)->gboolean{
        auto b = static_cast<Browser*>(data);
        if (b->filters.pending()) return G_SOURCE_CONTINUE;
        auto web = current(b)->web;
        if (!b->filters.active() || webkit_web_view_get_user_content_manager(web) != b->filters.manager()) {
            g_application_quit(G_APPLICATION(b->app));
            return G_SOURCE_REMOVE;
        }
        b->filters.test_apply(b->filter_menu,"");
        if (b->filters.active()) {
            g_application_quit(G_APPLICATION(b->app));
            return G_SOURCE_REMOVE;
        }
        navigate(current(b),std::string(g_getenv("SAPPION_TEST_ORIGIN"))+"/first");
        return G_SOURCE_REMOVE;
    },normal);
    g_timeout_add_seconds(30, +[](gpointer data)->gboolean{
        g_application_quit(G_APPLICATION(data)); return G_SOURCE_REMOVE;
    },app);
}
#endif
} // namespace

int main(int argc, char** argv) {
    umask(0077);
    std::string initial;
#ifdef DYNAMIC_BROWSER_SELF_TEST
    if (!g_getenv("SAPPION_TEST_ORIGIN") || argc != 2 || std::string_view(argv[1]) != "--self-test") return 2;
#else
    if (argc > 2 || (argc == 2 && !allow_navigation(argv[1]))) return 2;
    if (argc == 2) initial = argv[1];
#endif
    auto app = gtk_application_new(app_id,G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app,"startup",G_CALLBACK(style),nullptr);
#ifdef DYNAMIC_BROWSER_SELF_TEST
    g_signal_connect(app,"activate",G_CALLBACK(smoke),nullptr);
#else
    g_signal_connect(app,"activate",G_CALLBACK(+[](GtkApplication* a,std::string* uri){
        create_window(a,false,*uri);
    }),&initial);
#endif
    char* args[] = {argv[0],nullptr};
    const int status=g_application_run(G_APPLICATION(app),1,args);
    g_object_unref(app);
#ifdef DYNAMIC_BROWSER_SELF_TEST
    return status ? status : test_status;
#else
    return status;
#endif
}
