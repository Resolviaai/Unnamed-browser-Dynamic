#pragma once
#include "blocking_rules.hpp"
#include <gtk/gtk.h>
#include <webkit/webkit.h>
#include <glib/gstdio.h>
#include <unistd.h>
#include <memory>

namespace dynamic_browser {
// One controller per window. A shared content manager covers existing and future
// tabs. The manager, editor and compiler are created only on demand.
class ContentFilter {
    WebKitUserContentManager* content_{};
    GtkWidget *entry_{}, *apply_{}, *status_{};
    bool busy_{}, active_{};

    struct Job {
        GWeakRef panel{};
        gchar* path{};
        ~Job() {
            g_weak_ref_clear(&panel);
            // Only remove files in the unique directory created for this job.
            if (auto dir = g_dir_open(path,0,nullptr)) {
                while (auto file = g_dir_read_name(dir)) {
                    auto child = g_build_filename(path,file,nullptr);
                    g_unlink(child);
                    g_free(child);
                }
                g_dir_close(dir);
            }
            g_rmdir(path);
            g_free(path);
        }
    };

    void status(const char* text, bool busy = false) {
        busy_ = busy;
        gtk_label_set_text(GTK_LABEL(status_),text);
        gtk_widget_set_sensitive(entry_,!busy);
        gtk_widget_set_sensitive(apply_,!busy);
    }
    static void compiled(GObject* source, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Job> job(static_cast<Job*>(data));
        auto filter = webkit_user_content_filter_store_save_finish(
            WEBKIT_USER_CONTENT_FILTER_STORE(source),result,nullptr);
        // Closing the window while compilation runs must not access freed UI.
        if (auto panel = g_weak_ref_get(&job->panel)) {
            auto self = static_cast<ContentFilter*>(g_object_get_data(G_OBJECT(panel),"filter-controller"));
            if (self && filter) {
                webkit_user_content_manager_remove_all_filters(self->manager());
                webkit_user_content_manager_add_filter(self->manager(),filter);
                self->active_ = true;
                self->status("Active in this window. Reload open pages to apply.");
            } else if (self) self->status("Could not compile. Existing rules unchanged.");
            g_object_unref(panel);
        }
        if (filter) webkit_user_content_filter_unref(filter);
    }

    void apply() {
        if (busy_) return;
        std::string_view text = gtk_editable_get_text(GTK_EDITABLE(entry_));
        if (text.empty()) {
            if (content_) webkit_user_content_manager_remove_all_filters(content_);
            active_ = false;
            return status("Off. Reload open pages to apply.");
        }
        auto rules = blocking_rules(text);
        if (rules.empty()) return status("Use up to 64 exact hostnames, separated by commas.");

        // Keep WebKit's compiled file out of persistent browser storage.
        const auto runtime = g_getenv("XDG_RUNTIME_DIR");
        struct stat info{};
        if (!runtime || !g_path_is_absolute(runtime) || g_lstat(runtime,&info) != 0 ||
            !S_ISDIR(info.st_mode) || info.st_uid != geteuid() || (info.st_mode & 0077))
            return status("A private runtime directory is required.");
        auto path = g_build_filename(runtime,"dynamic-filter-XXXXXX",nullptr);
        if (!g_mkdtemp(path)) {
            g_free(path);
            return status("Could not create temporary filter storage.");
        }
        auto job = new Job{};
        job->path = path;
        g_weak_ref_init(&job->panel,G_OBJECT(panel_));
        auto store = webkit_user_content_filter_store_new(path);
        auto bytes = g_bytes_new(rules.data(),rules.size());
        status("Compiling rules locally…",true);
        webkit_user_content_filter_store_save(store,"hosts",bytes,nullptr,compiled,job);
        g_bytes_unref(bytes);
        g_object_unref(store);
    }

    GtkWidget* panel_{};
    void editor(GtkMenuButton* button) {
        auto popover = gtk_popover_new();
        auto box = gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
        panel_ = box;
        g_object_set_data(G_OBJECT(box),"filter-controller",this);
        g_object_add_weak_pointer(G_OBJECT(box),reinterpret_cast<gpointer*>(&panel_));
        gtk_widget_set_margin_start(box,12);
        gtk_widget_set_margin_end(box,12);
        gtk_widget_set_margin_top(box,12);
        gtk_widget_set_margin_bottom(box,12);
        auto heading = gtk_label_new("Block third-party requests to exact hosts");
        gtk_widget_add_css_class(heading,"heading");
        gtk_box_append(GTK_BOX(box),heading);
        entry_ = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry_),"ads.example.org, metrics.example.org");
        gtk_entry_set_max_length(GTK_ENTRY(entry_),filter_input_limit);
        gtk_entry_set_input_hints(GTK_ENTRY(entry_),static_cast<GtkInputHints>(GTK_INPUT_HINT_NO_SPELLCHECK | GTK_INPUT_HINT_PRIVATE));
        gtk_accessible_update_property(GTK_ACCESSIBLE(entry_),GTK_ACCESSIBLE_PROPERTY_LABEL,"Third-party hosts",-1);
        gtk_box_append(GTK_BOX(box),entry_);
        status_ = gtk_label_new("This window only. Apply an empty list to turn off.");
        gtk_widget_add_css_class(status_,"dim-label");
        gtk_box_append(GTK_BOX(box),status_);
        apply_ = gtk_button_new_with_label("Apply");
        gtk_box_append(GTK_BOX(box),apply_);
        auto submit = +[](GtkWidget*,ContentFilter* self){self->apply();};
        g_signal_connect(entry_,"activate",G_CALLBACK(submit),this);
        g_signal_connect(apply_,"clicked",G_CALLBACK(submit),this);
        gtk_popover_set_child(GTK_POPOVER(popover),box);
        gtk_menu_button_set_popover(button,popover);
    }

public:
    ContentFilter() = default;
    ContentFilter(const ContentFilter&) = delete;
    ContentFilter& operator=(const ContentFilter&) = delete;
    ~ContentFilter() {
        if (panel_) {
            g_object_set_data(G_OBJECT(panel_),"filter-controller",nullptr);
            g_object_remove_weak_pointer(G_OBJECT(panel_),reinterpret_cast<gpointer*>(&panel_));
        }
        g_clear_object(&content_);
    }

    WebKitUserContentManager* manager() {
        if (!content_) content_ = webkit_user_content_manager_new();
        return content_;
    }

    GtkWidget* menu() {
        auto button = gtk_menu_button_new();
        gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(button),"view-filter-symbolic");
        gtk_menu_button_set_has_frame(GTK_MENU_BUTTON(button),FALSE);
        gtk_widget_set_tooltip_text(button,"Content filters");
        gtk_accessible_update_property(GTK_ACCESSIBLE(button),GTK_ACCESSIBLE_PROPERTY_LABEL,"Content filters",-1);
        gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(button),
            +[](GtkMenuButton* m,gpointer data){static_cast<ContentFilter*>(data)->editor(m);},this,nullptr);
        return button;
    }
#ifdef DYNAMIC_BROWSER_SELF_TEST
    void test_apply(GtkWidget* button, const char* input) {
        if (!panel_) editor(GTK_MENU_BUTTON(button));
        gtk_editable_set_text(GTK_EDITABLE(entry_),input);
        apply();
    }
    bool pending() const {return busy_;}
    bool active() const {return active_;}
#endif
};
} // namespace dynamic_browser
