// gtklock power module: shutdown / suspend / hibernate
// Based on gtklock-powerbar-module by Jovan Lanik (MIT)

#include "gtklock-module.h"

#define MODULE_DATA(x) (x->module_data[self_id])
#define POWER(x) ((struct power *)MODULE_DATA(x))

extern void config_load(const char *path, const char *group, GOptionEntry entries[]);

struct power {
	GtkWidget *revealer;
	GtkWidget *box;
	GtkWidget *shutdown_button;
	GtkWidget *suspend_button;
	GtkWidget *hibernate_button;
};

const gchar module_name[] = "power";
const guint module_major_version = 5;
const guint module_minor_version = 0;

static int self_id;

static gboolean show_labels = FALSE;
static gboolean linked_buttons = FALSE;
static gchar *shutdown_command = "systemctl poweroff";
static gchar *suspend_command = "systemctl suspend";
static gchar *hibernate_command = "systemctl hibernate";
static gint button_timeout = 500;

GOptionEntry module_entries[] = {
	{ "show-labels", 0, 0, G_OPTION_ARG_NONE, &show_labels, NULL, NULL },
	{ "linked-buttons", 0, 0, G_OPTION_ARG_NONE, &linked_buttons, NULL, NULL },
	{ "shutdown-command", 0, 0, G_OPTION_ARG_STRING, &shutdown_command, NULL, NULL },
	{ "suspend-command", 0, 0, G_OPTION_ARG_STRING, &suspend_command, NULL, NULL },
	{ "hibernate-command", 0, 0, G_OPTION_ARG_STRING, &hibernate_command, NULL, NULL },
	{ "button-timeout", 0, 0, G_OPTION_ARG_INT, &button_timeout, NULL, NULL },
	{ NULL },
};

static gboolean button_timeout_handler(gpointer user_data) {
	gtk_widget_set_sensitive(GTK_WIDGET(user_data), TRUE);
	return G_SOURCE_REMOVE;
}

static void button_clicked(GtkButton *self, gpointer user_data) {
	if(button_timeout > 0) {
		gtk_widget_set_sensitive(GTK_WIDGET(self), FALSE);
		g_timeout_add(button_timeout, G_SOURCE_FUNC(button_timeout_handler), self);
	}
	g_spawn_command_line_async(user_data, NULL);
}

static GtkWidget *new_power_button(const char *icon, const char *label,
		const char *tooltip, const char *command) {
	GtkWidget *button;

	if(icon != NULL) {
		button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
		gtk_button_set_always_show_image(GTK_BUTTON(button), TRUE);
	}
	else
		button = gtk_button_new_with_label(label);

	gtk_widget_set_tooltip_text(button, tooltip);
	if(show_labels && label != NULL)
		gtk_button_set_label(GTK_BUTTON(button), label);

	if(command != NULL && command[0] != '\0') {
		g_signal_connect(button, "clicked", G_CALLBACK(button_clicked), (gpointer)command);
		gtk_widget_show(button);
	}
	else
		gtk_widget_hide(button);

	return button;
}

static void setup_powerbar(struct Window *ctx) {
	if(MODULE_DATA(ctx) != NULL) {
		gtk_widget_destroy(POWER(ctx)->revealer);
		g_free(MODULE_DATA(ctx));
		MODULE_DATA(ctx) = NULL;
	}
	MODULE_DATA(ctx) = g_malloc0(sizeof(struct power));

	POWER(ctx)->revealer = gtk_revealer_new();
	g_object_set(POWER(ctx)->revealer, "margin", 16, NULL);
	gtk_widget_set_halign(POWER(ctx)->revealer, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(POWER(ctx)->revealer, GTK_ALIGN_END);
	gtk_widget_set_name(POWER(ctx)->revealer, "powerbar-revealer");
	gtk_revealer_set_reveal_child(GTK_REVEALER(POWER(ctx)->revealer), TRUE);
	gtk_revealer_set_transition_type(GTK_REVEALER(POWER(ctx)->revealer), GTK_REVEALER_TRANSITION_TYPE_NONE);
	gtk_overlay_add_overlay(GTK_OVERLAY(ctx->overlay), POWER(ctx)->revealer);

	if(linked_buttons) {
		POWER(ctx)->box = gtk_button_box_new(GTK_ORIENTATION_HORIZONTAL);
		gtk_button_box_set_layout(GTK_BUTTON_BOX(POWER(ctx)->box), GTK_BUTTONBOX_EXPAND);
	} else
		POWER(ctx)->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

	gtk_widget_set_halign(POWER(ctx)->box, GTK_ALIGN_CENTER);
	gtk_widget_set_name(POWER(ctx)->box, "powerbar-box");
	gtk_container_add(GTK_CONTAINER(POWER(ctx)->revealer), POWER(ctx)->box);

	POWER(ctx)->shutdown_button = new_power_button(
		NULL, "⏻", "Выключение", shutdown_command);
	gtk_widget_set_name(POWER(ctx)->shutdown_button, "shutdown-button");

	POWER(ctx)->suspend_button = new_power_button(
		NULL, "☾", "Сон", suspend_command);
	gtk_widget_set_name(POWER(ctx)->suspend_button, "suspend-button");

	POWER(ctx)->hibernate_button = new_power_button(
		NULL, "❄", "Гибернация", hibernate_command);
	gtk_widget_set_name(POWER(ctx)->hibernate_button, "hibernate-button");

	gtk_container_add(GTK_CONTAINER(POWER(ctx)->box), POWER(ctx)->shutdown_button);
	gtk_container_add(GTK_CONTAINER(POWER(ctx)->box), POWER(ctx)->suspend_button);
	gtk_container_add(GTK_CONTAINER(POWER(ctx)->box), POWER(ctx)->hibernate_button);

	gtk_widget_show_all(POWER(ctx)->revealer);
}

void on_activation(struct GtkLock *gtklock, int id) {
	(void)gtklock;
	self_id = id;
}

void on_focus_change(struct GtkLock *gtklock, struct Window *win, struct Window *old) {
	setup_powerbar(win);
	if(gtklock->hidden)
		gtk_revealer_set_reveal_child(GTK_REVEALER(POWER(win)->revealer), FALSE);
	if(old != NULL && win != old)
		gtk_revealer_set_reveal_child(GTK_REVEALER(POWER(old)->revealer), FALSE);
}

void on_window_destroy(struct GtkLock *gtklock, struct Window *ctx) {
	(void)gtklock;
	if(MODULE_DATA(ctx) != NULL) {
		gtk_widget_destroy(POWER(ctx)->revealer);
		g_free(MODULE_DATA(ctx));
		MODULE_DATA(ctx) = NULL;
	}
}

void on_idle_hide(struct GtkLock *gtklock) {
	if(gtklock->focused_window && MODULE_DATA(gtklock->focused_window) != NULL) {
		GtkRevealer *revealer = GTK_REVEALER(POWER(gtklock->focused_window)->revealer);
		gtk_revealer_set_reveal_child(revealer, FALSE);
	}
}

void on_idle_show(struct GtkLock *gtklock) {
	if(gtklock->focused_window && MODULE_DATA(gtklock->focused_window) != NULL) {
		GtkRevealer *revealer = GTK_REVEALER(POWER(gtklock->focused_window)->revealer);
		gtk_revealer_set_reveal_child(revealer, TRUE);
	}
}
