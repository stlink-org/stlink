/**
  ******************************************************************************
  * @file             gui.c
  * @brief            stlink-gui
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <gtk/gtk.h>

#include <stlink.h>

#include <chipid.h>
#include <common_flash.h>
#include <logging.h>
#include <read_write.h>
#include <stlink_fs.h>
#include <usb.h>

#include "gui.h"


#define MEM_READ_SIZE 1024

G_DEFINE_TYPE(STlinkGUI, stlink_gui, G_TYPE_OBJECT);

/**
  * @brief  Initialise the class STlinkGUI (required by G_DEFINE_TYPE(), nothing to do).
  * @param  klass The class
  * @retval None
  */
static void stlink_gui_class_init(STlinkGUIClass *klass) { (void)klass; }

/**
  * @brief  Initialise a new STlinkGUI instance (required by G_DEFINE_TYPE()).
  * @param  self The instance, GObject has filled it with zeros
  * @retval None
  */
static void stlink_gui_init(STlinkGUI *self) { (void)self; }

static void help(void) {
    puts("usage: stlink-gui [options] file\n");
    puts("options:");
    puts("  --version/-v           Print version information.");
    puts("  --help/-h              Show this help.");
    puts("");
    puts("examples:");
    puts("  stlink-gui path/to/file");
}

static gboolean set_info_error_message_idle(STlinkGUI *gui) {
    if(gui->error_message != NULL) {
        gchar *markup;

        markup = g_markup_printf_escaped("<b>%s</b>", gui->error_message);
        gtk_label_set_markup(gui->infolabel, markup);
        gtk_info_bar_set_message_type(gui->infobar, GTK_MESSAGE_ERROR);
        gtk_widget_set_visible(GTK_WIDGET(gui->infobar), TRUE);

        g_free(markup);
        g_free(gui->error_message);
        gui->error_message = NULL;
    }

    return (FALSE);
}

static void stlink_gui_set_info_error_message(STlinkGUI *gui, const gchar *message) {
    gui->error_message = g_strdup(message);
    g_idle_add((GSourceFunc)set_info_error_message_idle, gui);
}

static void stlink_gui_set_sensitivity(STlinkGUI *gui, gboolean sensitivity) {
    gtk_widget_set_sensitive(GTK_WIDGET(gui->open_button), sensitivity);

    if(sensitivity && gui->sl) {
        gtk_widget_set_sensitive(GTK_WIDGET(gui->disconnect_button), sensitivity);
    }

    if(sensitivity && !gui->sl) {
        gtk_widget_set_sensitive(GTK_WIDGET(gui->connect_button), sensitivity);
    }

    if(sensitivity && gui->sl && gui->filename) {
        gtk_widget_set_sensitive(GTK_WIDGET(gui->flash_button), sensitivity);
    }

    gtk_widget_set_sensitive(GTK_WIDGET(gui->reset_button), sensitivity && (gui->sl != NULL));

    gtk_widget_set_sensitive(GTK_WIDGET(gui->export_button), sensitivity && (gui->sl != NULL));

    gtk_widget_set_sensitive(GTK_WIDGET(gui->erase_button), sensitivity && (gui->sl != NULL));
}

static void mem_view_init_headers(GtkTreeView *view) {
    GtkCellRenderer *renderer;
    gint i;

    g_return_if_fail(view != NULL);

    renderer = gtk_cell_renderer_text_new();
    gtk_tree_view_insert_column_with_attributes(view, -1, "Address", renderer, "text", 0, /* column */ NULL);

    for(i = 0; i < 4; i++) {
        gchar *label;

        label = g_strdup_printf("%X", i * 4);
        renderer = gtk_cell_renderer_text_new();
        gtk_tree_view_insert_column_with_attributes(view, -1, label, renderer, "text", (i + 1), /* column */ NULL);
        g_free(label);
    }

    for(i = 0; i < 5; i++) {
        GtkTreeViewColumn *column = gtk_tree_view_get_column(view, i);
        gtk_tree_view_column_set_expand(column, TRUE);
    }
}

static void mem_view_add_as_hex(GtkListStore *store,
                                GtkTreeIter *iter,
                                gint column,
                                guint32 value) {
    gchar     *hex_str;

    hex_str = g_strdup_printf("0x%08X", value);
    gtk_list_store_set(store, iter, column, hex_str, -1);
    g_free(hex_str);
}

/**
  * @brief  Private Helper Function
  *         Append a buffer to a memory view as rows of four 32 bit words.
  * @param  store   List store of the view
  * @param  iter    Receives the last row added
  * @param  address Address shown for the first byte
  * @param  buffer  The bytes
  * @param  len     Number of bytes in @p buffer
  * @retval None
  * @note   The words are little endian, as in the target. If @p len is no multiple
  *         of 4, the last word is shown with the missing bytes as 0; it was read up
  *         to 3 bytes behind the buffer.
  */
static void mem_view_add_buffer(GtkListStore *store,
                                GtkTreeIter *iter,
                                guint32 address,
                                guchar *buffer,
                                gint len) {
    guchar word[4];
    gint i, step;
    gint column = 0;

    step = sizeof(word);

    for(i = 0; i < len; i += step) {
        memset(word, 0, sizeof(word));
        memcpy(word, &buffer[i], MIN(step, len - i));

        if(column == 0) {
            gtk_list_store_append(store, iter); // new row
            mem_view_add_as_hex(store, iter, column, (address + i)); // add address
        }

        mem_view_add_as_hex(store, iter, (column + 1), stlink_buf_read_u32(word, 0));
        column = (column + 1) % step;
    }
}

/**
  * @brief  Convert a hexadecimal string, e.g. an address entered by the user.
  * @param  str The string, with or without "0x"
  * @param  err Receives an error if the string is no number or exceeds 32 bits
  * @retval The value, UINT32_MAX on error
  * @note   errno is set to 0 before strtoul(), which sets it only on an error
  *         (strtoul(3): "the calling program should set errno to 0 before the
  *         call"); a value left by an earlier call rejected valid input. The
  *         value is checked before it is narrowed to 32 bits, as an unsigned
  *         long of 64 bits takes e.g. 0x108000000 without an error.
  */
static guint32 hexstr_to_guint32(const gchar *str, GError **err) {
    unsigned long val;
    gchar *end_ptr;

    errno = 0;
    val = strtoul(str, &end_ptr, 16);

    if(errno != 0 || val > UINT32_MAX) {
        g_set_error(err, g_quark_from_string("hextou32"), 1, "Invalid hexstring");
        return (UINT32_MAX);
    }

    if(end_ptr == str) {
        g_set_error(err, g_quark_from_string("hextou32"), 2, "Invalid hexstring");
        return (UINT32_MAX);
    }

    return ((guint32) val);
}

static void stlink_gui_update_mem_view(STlinkGUI *gui, struct mem_t *mem, GtkTreeView *view) {
    GtkListStore *store;
    GtkTreeIter iter;

    store = GTK_LIST_STORE(gtk_tree_view_get_model(view));

    mem_view_add_buffer(store, &iter, mem->base, mem->memory, (gint)mem->size);

    gtk_widget_set_visible(GTK_WIDGET(gui->progress.bar), FALSE);
    gtk_progress_bar_set_fraction(gui->progress.bar, 0);
    stlink_gui_set_sensitivity(gui, TRUE);
}

static gboolean stlink_gui_update_devmem_view(STlinkGUI *gui) {
    stlink_gui_update_mem_view(gui, &gui->flash_mem, gui->devmem_treeview);
    return (FALSE);
}

/**
  * @brief  Read the flash of the target into the device memory view (thread function).
  * @param  data Pointer to the STlinkGUI instance
  * @retval NULL
  * @note   A read is detected as failed by the return value of
  *         stlink_read_mem(). As the error path is reachable (e.g. a bus
  *         fault on the target), it leaves an empty buffer of size 0 and
  *         restores the window like a successful read: otherwise the buttons
  *         would stay disabled and an export would read from a NULL buffer.
  * @note   The flash is read in blocks of MEM_READ_SIZE bytes with
  *         stlink_read_mem() directly into the buffer. A last block that is
  *         not a multiple of 4 bytes is read up to the next word on the
  *         target, but only the bytes of the flash are copied.
  * @note   A failed read is logged as an error here: stlink_read_mem() logs it
  *         at debug level only.
  */
static gpointer stlink_gui_populate_devmem_view(gpointer data) {
    guint off;
    stm32_addr_t addr;
    uint32_t flash_size;

    g_return_val_if_fail(STLINK_IS_GUI(data), NULL);
    STlinkGUI *gui = (STlinkGUI *)data;

    g_return_val_if_fail((gui != NULL), NULL);
    g_return_val_if_fail((gui->sl != NULL), NULL);

    addr = stlink_get_flash_base(gui->sl);
    flash_size = stlink_get_flash_size(gui->sl);

    if(gui->flash_mem.memory) {
        g_free(gui->flash_mem.memory);
    }

    gui->flash_mem.memory = g_malloc(flash_size);
    gui->flash_mem.size   = flash_size;
    gui->flash_mem.base   = addr;

    for(off = 0; off < flash_size; off += MEM_READ_SIZE) {
        guint n_read = MEM_READ_SIZE;

        if(off + MEM_READ_SIZE > flash_size) {
            n_read = (guint)flash_size - off;
        }

        if(stlink_read_mem(gui->sl, addr + off, gui->flash_mem.memory + off, n_read) != 0) {
            ELOG("Failed to read %u bytes from %#010x\n", (uint32_t) n_read, addr + off);
            stlink_gui_set_info_error_message(gui, "Failed to read memory");
            g_free(gui->flash_mem.memory);
            gui->flash_mem.memory = NULL;
            gui->flash_mem.size = 0;
            // empty view, hide the progress bar and enable the buttons again
            g_idle_add((GSourceFunc)stlink_gui_update_devmem_view, gui);
            return (NULL);
        }

        gui->progress.fraction = (gdouble)(off + n_read) / flash_size;
    }

    g_idle_add((GSourceFunc)stlink_gui_update_devmem_view, gui);
    return (NULL);
}

/**
  * @brief  Show the loaded file in the file memory view (idle callback after loading).
  * @param  gui Pointer to the STlinkGUI instance
  * @retval FALSE, to remove the idle callback
  * @note   Also sets the default address of the flash dialog: the start address
  *         of an Intel HEX file, or an empty entry for a binary file, which
  *         flash_button_cb() fills with the start of the flash.
  * @note   If the file could not be loaded (file_mem is empty, the error is
  *         shown in the info bar) or holds no data, no file is selected: the
  *         tab shows "No file" as at start-up (stlink-gui.ui) and the flash
  *         button is disabled, instead of the content of the previous file
  *         under the name of the new one.
  */
static gboolean stlink_gui_update_filemem_view(STlinkGUI *gui) {
    GtkWidget *page = gtk_notebook_get_nth_page(gui->notebook, 1);

    if(gui->file_mem.memory == NULL) {
        g_free(gui->filename);
        gui->filename = NULL;
        gtk_notebook_set_tab_label_text(gui->notebook, page, "No file");
    } else {
        gchar *basename = g_path_get_basename(gui->filename);
        gtk_notebook_set_tab_label_text(gui->notebook, page, basename);
        g_free(basename);

        if(g_str_has_suffix(gui->filename, ".hex")) {
            gchar *address = g_strdup_printf("0x%08X", gui->file_mem.base);
            gtk_editable_set_text(GTK_EDITABLE(gui->flash_dialog_entry), address);
            g_free(address);
        } else {
            gtk_editable_set_text(GTK_EDITABLE(gui->flash_dialog_entry), "");
        }
    }

    stlink_gui_update_mem_view(gui, &gui->file_mem, gui->filemem_treeview);

    if(gui->filename == NULL) { gtk_widget_set_sensitive(GTK_WIDGET(gui->flash_button), FALSE); }

    return (FALSE);
}

/**
  * @brief  Load the file to write into file_mem (thread function).
  * @param  data Pointer to the STlinkGUI instance
  * @retval NULL
  * @note   A file ending in .hex is parsed as Intel HEX, file_mem.base is its
  *         start address. Any other file is loaded as binary with base 0, so
  *         its view shows offsets and the address of a hex file loaded before
  *         is not taken over.
  * @note   If the file cannot be loaded, file_mem is left empty (the previous
  *         file is dropped), which stlink_gui_update_filemem_view() shows as
  *         no file.
  * @note   The file is loaded into a buffer of its own, which replaces the
  *         content of file_mem at the end. file_mem is not accessed between
  *         the release of the previous content and that replacement.
  * @note   A binary file of more than G_MAXINT - MEM_READ_SIZE bytes is rejected
  *         as too large: the read loop counts its offset in a gint. A file that
  *         ends before its reported size is loaded up to its end.
  */
static gpointer stlink_gui_populate_filemem_view(gpointer data) {
    GFile *file;
    GFileInfo *file_info;
    GInputStream *input_stream;
    gint off;
    GError *err = NULL;
    guchar *memory = NULL; // content of the new file, NULL if it cannot be loaded
    gsize size = 0;
    guint32 base = 0;

    g_return_val_if_fail(STLINK_IS_GUI(data), NULL);
    STlinkGUI *gui = (STlinkGUI *)data;

    g_return_val_if_fail(gui != NULL, NULL);
    g_return_val_if_fail(gui->filename != NULL, NULL);

    if(g_str_has_suffix(gui->filename, ".hex")) {
        /* If the file has prefix .hex - try to interpret it as Intel-HEX.
         * It's difficult to merge the world of standard functions and GLib, so do it simple:
         * Load whole file into buffer and copy the data to the destination afterwards.
         * In the meanwhile we loose the displaying of the progress and need double memory.
         */

        uint8_t* mem   = NULL;
        uint32_t ihex_size = 0;
        uint32_t begin = 0;
        int32_t res = stlink_parse_ihex(gui->filename, 0, &mem, &ihex_size, &begin);

        if(res == 0) {
            size   = ihex_size;
            base   = begin;
            memory = g_malloc(size);

            memcpy(memory, mem, size);
        } else {
            stlink_gui_set_info_error_message(gui, "Cannot interpret the file as Intel-HEX");
        }

        free(mem);
    } else {
        file = g_file_new_for_path(gui->filename);
        input_stream = G_INPUT_STREAM(g_file_read(file, NULL, &err));

        if(err) {
            stlink_gui_set_info_error_message(gui, err->message);
            g_error_free(err);
            goto out;
        }

        file_info = g_file_input_stream_query_info(
            G_FILE_INPUT_STREAM(input_stream), G_FILE_ATTRIBUTE_STANDARD_SIZE, NULL, &err);

        if(err) {
            stlink_gui_set_info_error_message(gui, err->message);
            g_error_free(err);
            goto out_input;
        }

        goffset file_size = g_file_info_get_size(file_info);
        g_object_unref(file_info);

        // the loop below counts the offset in a gint and adds MEM_READ_SIZE to it
        if((file_size < 0) || (file_size > G_MAXINT - MEM_READ_SIZE)) {
            stlink_gui_set_info_error_message(gui, "File too large.");
            goto out_input;
        }

        size   = file_size; // a binary file has no address (base 0), its view shows offsets
        memory = g_malloc(size);

        for(off = 0; off < (gint)size; off += MEM_READ_SIZE) {
            guint n_read = MEM_READ_SIZE;

            if(off + MEM_READ_SIZE > (gint)size) {
                n_read = (guint)size - off;
            }

            gsize done = 0;

            if(!g_input_stream_read_all(input_stream, memory + off, n_read, &done, NULL, &err)) {
                stlink_gui_set_info_error_message(gui, err->message);
                g_error_free(err);
                g_free(memory);
                memory = NULL;
                size   = 0;
                goto out_input;
            }

            if(done < n_read) { // the file became shorter
                size = off + done;
                break;
            }

            gui->progress.fraction = (gdouble)(off + n_read) / size;
        }

out_input: g_object_unref(input_stream);
out:       g_object_unref(file);
    }

    g_free(gui->file_mem.memory);
    gui->file_mem.memory = memory;
    gui->file_mem.size   = size;
    gui->file_mem.base   = base;

    g_idle_add((GSourceFunc)stlink_gui_update_filemem_view, gui);
    return (NULL);
}

static void mem_jmp(GtkTreeView *view,
                    GtkEntry *entry,
                    guint32 base_addr,
                    gsize size,
                    GError **err) {
    GtkTreeModel *model;
    guint32 jmp_addr;
    GtkTreeIter iter;

    jmp_addr = hexstr_to_guint32(gtk_editable_get_text(GTK_EDITABLE(entry)), err);

    if(err && *err) { return; }

    if(jmp_addr < base_addr || jmp_addr > base_addr + size) {
        g_set_error(err, g_quark_from_string("mem_jmp"), 1, "Invalid address");
        return;
    }

    model = gtk_tree_view_get_model(view);

    if(!model) { return; }

    if(gtk_tree_model_get_iter_first(model, &iter)) {
        do {
            guint32 addr;
            GValue value = G_VALUE_INIT;

            gtk_tree_model_get_value(model, &iter, 0, &value);

            if(G_VALUE_HOLDS_STRING(&value)) {
                addr = hexstr_to_guint32(g_value_get_string(&value), err);

                if(!*err) {
                    if(addr == (jmp_addr & 0xFFFFFFF0)) {
                        GtkTreeSelection *selection;
                        GtkTreePath *path;

                        selection = gtk_tree_view_get_selection(view);
                        path      = gtk_tree_model_get_path(model, &iter);

                        gtk_tree_selection_select_iter(selection, &iter);
                        gtk_tree_view_scroll_to_cell(view, path, NULL, TRUE, 0.0, 0.0);
                        gtk_tree_path_free(path);
                    }
                }
            }

            g_value_unset(&value);
        } while (gtk_tree_model_iter_next(model, &iter));
    }
}

/**
  * @brief  Scroll the device memory view to the address entered in its jump entry.
  * @param  widget The jump button (unused)
  * @param  data   Pointer to the STlinkGUI instance
  * @retval None
  * @note   The flash range is read with stlink_get_flash_base() and
  *         stlink_get_flash_size().
  */
static void devmem_jmp_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    GError *err = NULL;
    (void)widget;

    gui = STLINK_GUI(data);

    mem_jmp(gui->devmem_treeview,
            gui->devmem_jmp_entry,
            stlink_get_flash_base(gui->sl),
            stlink_get_flash_size(gui->sl),
            &err);

    if(err) {
        stlink_gui_set_info_error_message(gui, err->message);
        g_error_free(err);
    }
}

/**
  * @brief  Scroll the file memory view to the address entered in its jump entry.
  * @param  widget The jump button (unused)
  * @param  data   Pointer to the STlinkGUI instance
  * @retval None
  * @note   The view shows the addresses from file_mem.base on: the start address
  *         of an Intel HEX file, 0 (offsets) for a binary file.
  */
static void filemem_jmp_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    GError *err = NULL;
    (void)widget;

    gui = STLINK_GUI(data);

    g_return_if_fail(gui->filename != NULL);

    mem_jmp(gui->filemem_treeview,
            gui->filemem_jmp_entry,
            gui->file_mem.base,
            gui->file_mem.size,
            &err);

    if(err) {
        stlink_gui_set_info_error_message(gui, err->message);
        g_error_free(err);
    }
}

static gchar *dev_format_chip_id(guint32 chip_id) {
    const struct stlink_chipid_params *params;

    params = stlink_chipid_get_params(chip_id);

    if(!params) { return (g_strdup_printf("0x%x", chip_id)); }

    return (g_strdup(params->dev_type));
}

static gchar *dev_format_mem_size(gsize flash_size) {
    return (g_strdup_printf("%u kB", (uint32_t) (flash_size / 1024)));
}


/**
  * @brief  Show the information of the connected target and start reading its flash.
  * @param  gui Pointer to the STlinkGUI instance
  * @retval None
  * @note   The target description is read with the accessor functions of the
  *         library (stlink_get_chip_id(), stlink_get_flash_size(), ...).
  */
static void stlink_gui_set_connected(STlinkGUI *gui) {
    gchar *tmp_str;
    GtkListStore *store;
    GtkTreeIter iter;

    gtk_statusbar_push(gui->statusbar, gtk_statusbar_get_context_id(gui->statusbar, "conn"), "Connected");

    gtk_widget_set_sensitive(GTK_WIDGET(gui->device_frame), TRUE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->devmem_box), TRUE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->connect_button), FALSE);

    if(gui->filename) {
        gtk_widget_set_sensitive(GTK_WIDGET(gui->flash_button), TRUE);
    }

    tmp_str = dev_format_chip_id(stlink_get_chip_id(gui->sl));
    gtk_label_set_text(gui->chip_id_label, tmp_str);
    g_free(tmp_str);

    tmp_str = g_strdup_printf("0x%x", stlink_get_core_id(gui->sl));
    gtk_label_set_text(gui->core_id_label, tmp_str);
    g_free(tmp_str);

    tmp_str = dev_format_mem_size(stlink_get_flash_size(gui->sl));
    gtk_label_set_text(gui->flash_size_label, tmp_str);
    g_free(tmp_str);

    tmp_str = dev_format_mem_size(stlink_get_sram_size(gui->sl));
    gtk_label_set_text(gui->ram_size_label, tmp_str);
    g_free(tmp_str);

    tmp_str = g_strdup_printf("0x%08X", stlink_get_flash_base(gui->sl));
    gtk_editable_set_text(GTK_EDITABLE(gui->devmem_jmp_entry), tmp_str);
    gtk_editable_set_editable(GTK_EDITABLE(gui->devmem_jmp_entry), TRUE);
    g_free(tmp_str);

    store = GTK_LIST_STORE(gtk_tree_view_get_model(gui->devmem_treeview));

    if(gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &iter)) {
        gtk_list_store_clear(store);
    }

    stlink_gui_set_sensitivity(gui, FALSE);
    gtk_notebook_set_current_page(gui->notebook, PAGE_DEVMEM);
    gtk_widget_set_visible(GTK_WIDGET(gui->progress.bar), TRUE);
    gtk_progress_bar_set_text(gui->progress.bar, "Reading memory");

    g_thread_new("devmem", (GThreadFunc)stlink_gui_populate_devmem_view, gui);
}

static void connect_button_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    (void)widget;

    gui = STLINK_GUI(data);

    if(gui->sl != NULL) { return; }

    gui->sl = stlink_open_usb(0, CONNECT_NORMAL, NULL, 0);

    if(gui->sl == NULL) {
        stlink_gui_set_info_error_message(gui, "Failed to connect to STLink.");
        return;
    }

    stlink_gui_set_connected(gui);
}

static void stlink_gui_set_disconnected(STlinkGUI *gui) {
    gtk_statusbar_push(gui->statusbar, gtk_statusbar_get_context_id(gui->statusbar, "conn"), "Disconnected");

    gtk_widget_set_sensitive(GTK_WIDGET(gui->device_frame), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->connect_button), TRUE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->disconnect_button), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->flash_button), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->reset_button), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->export_button), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(gui->erase_button), FALSE);
}

static void disconnect_button_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    (void)widget;

    gui = STLINK_GUI(data);

    if(gui->sl != NULL) {
        stlink_exit_debug_mode(gui->sl);
        stlink_close(gui->sl);
        gui->sl = NULL;
    }

    stlink_gui_set_disconnected(gui);
}


/* Load a file into the file memory view (takes ownership of 'filename') */
static void stlink_gui_load_file(STlinkGUI *gui, gchar *filename) {
    GtkListStore *store;
    GtkTreeIter iter;

    g_free(gui->filename);
    gui->filename = filename;

    store = GTK_LIST_STORE(gtk_tree_view_get_model(gui->filemem_treeview));

    if(gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &iter)) {
        gtk_list_store_clear(store);
    }

    stlink_gui_set_sensitivity(gui, FALSE);
    gtk_notebook_set_current_page(gui->notebook, PAGE_FILEMEM);
    gtk_widget_set_visible(GTK_WIDGET(gui->progress.bar), TRUE);
    gtk_progress_bar_set_text(gui->progress.bar, "Reading file");
    g_thread_new("file", (GThreadFunc)stlink_gui_populate_filemem_view, gui);
}

/* Returns the local path of the file selected in a file chooser (NULL if none) */
static gchar *file_chooser_get_path(GtkFileChooser *chooser) {
    GFile *file = gtk_file_chooser_get_file(chooser);
    gchar *path = NULL;

    if(file != NULL) {
        path = g_file_get_path(file);
        g_object_unref(file);
    }

    return (path);
}

static void open_file_response_cb(GtkNativeDialog *dialog, gint response, gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);

    if(response == GTK_RESPONSE_ACCEPT) {
        gchar *path = file_chooser_get_path(GTK_FILE_CHOOSER(dialog));

        if(path != NULL) {
            stlink_gui_load_file(gui, path);
        }
    }

    g_object_unref(dialog);
}

static void stlink_gui_open_file(STlinkGUI *gui) {
    GtkFileChooserNative *dialog;

    dialog = gtk_file_chooser_native_new("Open file",
                                         gui->window,
                                         GTK_FILE_CHOOSER_ACTION_OPEN,
                                         "_Open",
                                         "_Cancel");

    /* Start file chooser from last used directory */
    if(gui->filename != NULL) {
        GFile *file = g_file_new_for_path(gui->filename);
        GFile *last_dir = g_file_get_parent(file);

        if(last_dir != NULL) {
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), last_dir, NULL);
            g_object_unref(last_dir);
        }

        g_object_unref(file);
    }

    g_signal_connect(dialog, "response", G_CALLBACK(open_file_response_cb), gui);
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dialog), TRUE);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
}

static void open_button_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    (void)widget;

    gui = STLINK_GUI(data);
    stlink_gui_open_file(gui);
}

static gboolean stlink_gui_restore_after_background_thread(STlinkGUI *gui) {
    stlink_gui_set_sensitivity(gui, TRUE);
    gui->progress.activity_mode = FALSE;
    gtk_widget_set_visible(GTK_WIDGET(gui->progress.bar), FALSE);
    return (FALSE);
}

/**
  * @brief  Write the loaded file to the flash (thread function).
  * @param  data Pointer to the STlinkGUI instance
  * @retval NULL
  * @note   The file is written at flash_address, the address entered in the
  *         flash dialog and checked by flash_dialog_response_cb(). Before, the
  *         entered address was checked but the file was always written at the
  *         start of the flash.
  */
static gpointer stlink_gui_write_flash(gpointer data) {
    g_return_val_if_fail(STLINK_IS_GUI(data), NULL);
    STlinkGUI *gui = (STlinkGUI *)data;

    g_return_val_if_fail((gui->sl != NULL), NULL);
    g_return_val_if_fail((gui->filename != NULL), NULL);

    if(stlink_mwrite_flash(gui->sl, gui->file_mem.memory,
                            (uint32_t) gui->file_mem.size, gui->flash_address,
                            SECTION_ERASE) < 0) {
        stlink_gui_set_info_error_message(gui, "Failed to write to flash");
    }

    g_idle_add((GSourceFunc)stlink_gui_restore_after_background_thread, gui);
    return (NULL);
}

/**
  * @brief  Check the address entered in the flash dialog and start writing the file.
  * @param  dialog   The flash dialog
  * @param  response Response of the dialog, the file is written on GTK_RESPONSE_OK
  * @param  data     Pointer to the STlinkGUI instance
  * @retval None
  * @note   The flash range is read with stlink_get_flash_base() and
  *         stlink_get_flash_size(). The checked address is passed to
  *         stlink_gui_write_flash() in flash_address.
  */
static void flash_dialog_response_cb(GtkDialog *dialog, gint response, gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);
    guint32 address;
    GError *err = NULL;

    gtk_widget_set_visible(GTK_WIDGET(dialog), FALSE);

    if(response != GTK_RESPONSE_OK || gui->sl == NULL) { return; }

    address = hexstr_to_guint32(gtk_editable_get_text(GTK_EDITABLE(gui->flash_dialog_entry)), &err);

    if(err) {
        stlink_gui_set_info_error_message(gui, err->message);
        g_error_free(err);
    } else {
        const stm32_addr_t flash_base = stlink_get_flash_base(gui->sl);
        const uint32_t flash_size = stlink_get_flash_size(gui->sl);

        if(address > flash_base + flash_size || address < flash_base) {
            stlink_gui_set_info_error_message(gui, "Invalid address");
        } else if(address + gui->file_mem.size > flash_base + flash_size) {
            stlink_gui_set_info_error_message(gui, "Binary overwrites flash");
        } else {
            gui->flash_address = address;
            stlink_gui_set_sensitivity(gui, FALSE);
            gtk_progress_bar_set_text(gui->progress.bar, "Writing to flash");
            gui->progress.activity_mode = TRUE;
            gtk_widget_set_visible(GTK_WIDGET(gui->progress.bar), TRUE);
            g_thread_new("flash", (GThreadFunc)stlink_gui_write_flash, gui);
        }
    }
}

/**
  * @brief  Open the flash dialog, with the start of the flash as default address.
  * @param  widget The flash button (unused)
  * @param  data   Pointer to the STlinkGUI instance
  * @retval None
  * @note   The start of the flash is read with stlink_get_flash_base(). It is
  *         only filled in if the entry is empty: loading an Intel HEX file
  *         puts its start address there (stlink_gui_update_filemem_view()).
  */
static void flash_button_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    gchar *tmp_str;
    (void)widget;

    gui = STLINK_GUI(data);
    g_return_if_fail(gui->sl != NULL);

    if(!g_strcmp0(gtk_editable_get_text(GTK_EDITABLE(gui->flash_dialog_entry)), "")) {
        tmp_str = g_strdup_printf("0x%08X", stlink_get_flash_base(gui->sl));
        gtk_editable_set_text(GTK_EDITABLE(gui->flash_dialog_entry), tmp_str);
        g_free(tmp_str);
    }

    // the result is handled in flash_dialog_response_cb()
    gtk_window_present(GTK_WINDOW(gui->flash_dialog));
}


static void reset_button_cb(GtkWidget *widget, gpointer data) {
    STlinkGUI *gui;
    (void)widget;

    gui = STLINK_GUI(data);
    g_return_if_fail(gui->sl != NULL);

    stlink_exit_debug_mode(gui->sl);
    stlink_reset(gui->sl, RESET_AUTO);
    stlink_enter_swd_mode(gui->sl);

}

/**
  * @brief  Write the memory read from the device to a file.
  * @param  filename  File to write, an existing file is overwritten
  * @param  flash_mem The memory read from the device
  * @retval 0 on success, -1 if there is nothing to export or the file cannot
  *         be written
  * @note   After a failed read the buffer is empty (stlink_gui_populate_devmem_view()):
  *         the export fails then without creating a file, instead of writing
  *         an empty file and reporting success. A write error, also one that
  *         shows only when the file is closed, fails the export.
  */
static int32_t export_to_file(const char*filename, const struct mem_t flash_mem) {
    if(flash_mem.memory == NULL || flash_mem.size == 0) { return (-1); }

    printf("%s\n", filename);
    FILE * f = fopen(filename, "w");

    if(f == NULL) { return (-1); }

    for(gsize i = 0; i < flash_mem.size; i++) {
        if(fputc(flash_mem.memory[i], f) == EOF) {
            fclose(f);
            return (-1);
        }
    }

    return ((fclose(f) == 0) ? 0 : -1);
}

static void export_response_cb(GtkNativeDialog *dialog, gint response, gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);

    if(response == GTK_RESPONSE_ACCEPT) {
        gchar *filename = file_chooser_get_path(GTK_FILE_CHOOSER(dialog));

        if(filename == NULL || export_to_file(filename, gui->flash_mem) != 0) {
            stlink_gui_set_info_error_message(gui, "Failed to export flash");
        } else {
            stlink_gui_set_info_error_message(gui, "Export successful");
        }

        g_free(filename);
    }

    g_object_unref(dialog);
}

static void export_button_cb(GtkWidget *widget, gpointer data) {
    (void)widget;
    STlinkGUI * gui = STLINK_GUI(data);
    GtkFileChooserNative *dialog;

    // GTK4 file choosers always ask before overwriting an existing file
    dialog = gtk_file_chooser_native_new("Save as",
                                         gui->window,
                                         GTK_FILE_CHOOSER_ACTION_SAVE,
                                         "_Save",
                                         "_Cancel");

    g_signal_connect(dialog, "response", G_CALLBACK(export_response_cb), gui);
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dialog), TRUE);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
}

static gpointer stlink_gui_erase_flash(gpointer data) {
    g_return_val_if_fail(STLINK_IS_GUI(data), NULL);
    STlinkGUI *gui = STLINK_GUI(data);

    g_return_val_if_fail((gui->sl != NULL), NULL);

    if(stlink_erase_flash_mass(gui->sl) < 0) {
        stlink_gui_set_info_error_message(gui, "Failed to mass erase flash");
    } else {
        stlink_gui_set_info_error_message(gui, "Mass erased flash");
    }

    g_idle_add((GSourceFunc)stlink_gui_restore_after_background_thread, gui);
    return (NULL);
}

static void erase_dialog_response_cb(GtkDialog *dialog, gint response, gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);

    gtk_widget_set_visible(GTK_WIDGET(dialog), FALSE);

    if(response != GTK_RESPONSE_OK || gui->sl == NULL) { return; }

    stlink_gui_set_sensitivity(gui, FALSE);
    gtk_progress_bar_set_text(gui->progress.bar, "Mass erasing flash");
    gui->progress.activity_mode = TRUE;
    gtk_widget_set_visible(GTK_WIDGET(gui->progress.bar), TRUE);

    g_thread_new("erase_flash", (GThreadFunc)stlink_gui_erase_flash, gui);
}

static void erase_button_cb(GtkWidget *widget, gpointer data) {
    (void)widget;
    STlinkGUI *gui;

    gui = STLINK_GUI(data);
    g_return_if_fail(gui->sl != NULL);

    // the result is handled in erase_dialog_response_cb()
    gtk_window_present(GTK_WINDOW(gui->erase_dialog));
}

static gboolean progress_pulse_timeout(STlinkGUI *gui) {
    if(gui->progress.activity_mode) {
        gtk_progress_bar_pulse(gui->progress.bar);
    } else {
        gtk_progress_bar_set_fraction(gui->progress.bar, gui->progress.fraction);
    }

    return (TRUE);
}

static void notebook_switch_page_cb(GtkNotebook *notebook,
                                    GtkWidget *widget,
                                    guint page_num,
                                    gpointer data) {
    STlinkGUI *gui;
    (void)notebook;
    (void)widget;

    gui = STLINK_GUI(data);

    if(page_num == 1) {
        if(gui->filename == NULL) { stlink_gui_open_file(gui); }
    }
}

static gboolean dnd_drop_cb(GtkDropTarget *target,
                            const GValue *value,
                            gdouble x,
                            gdouble y,
                            gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);
    gchar *path;
    (void)target;
    (void)x;
    (void)y;

    if(!G_VALUE_HOLDS(value, G_TYPE_FILE)) { return (FALSE); }

    path = g_file_get_path(G_FILE(g_value_get_object(value)));

    if(path == NULL) { return (FALSE); } // not a local file

    stlink_gui_load_file(gui, path);
    return (TRUE);
}

static void stlink_gui_init_dnd(STlinkGUI *gui) {
    GtkDropTarget *target = gtk_drop_target_new(G_TYPE_FILE, GDK_ACTION_COPY);

    g_signal_connect(target, "drop", G_CALLBACK(dnd_drop_cb), gui);
    gtk_widget_add_controller(GTK_WIDGET(gui->window), GTK_EVENT_CONTROLLER(target));
}

static void infobar_response_cb(GtkInfoBar *infobar, gint response, gpointer data) {
    (void)response;
    (void)data;

    gtk_widget_set_visible(GTK_WIDGET(infobar), FALSE);
}

/**
  * @brief  Private Helper Function
  *         Find the UI file.
  * @retval Path of the file, freed by the caller with g_free()
  * @note   Beside the program first, as the chip description files (stlink_init_chipids()): the
  *         packages and "cmake --install --prefix" install to another prefix than the one at
  *         configure time (STLINK_UI_DIR). The last choice is the working directory.
  */
static gchar *find_ui_file(void) {
    char exe_dir[1024];
    gchar *ui_file;

    if(stlink_exe_dir(exe_dir, sizeof(exe_dir))) {
        ui_file = g_build_filename(exe_dir, "../share/stlink/stlink-gui.ui", NULL);
        if(g_file_test(ui_file, G_FILE_TEST_EXISTS)) { return (ui_file); }
        g_free(ui_file);
    }

    ui_file = STLINK_UI_DIR "/stlink-gui.ui";
    return (g_strdup(g_file_test(ui_file, G_FILE_TEST_EXISTS) ? ui_file : "stlink-gui.ui"));
}

static void stlink_gui_build_ui(STlinkGUI *gui, GtkApplication *app) {
    GtkBuilder *builder;
    GtkListStore *devmem_store;
    GtkListStore *filemem_store;
    gchar *ui_file = find_ui_file();

    builder = gtk_builder_new();

    if(!gtk_builder_add_from_file(builder, ui_file, NULL)) {
        g_printerr("Failed to load UI file: %s\n", ui_file);
        exit(1);
    }
    g_free(ui_file);

    gui->window = GTK_WINDOW(gtk_builder_get_object(builder, "window"));
    gtk_window_set_application(gui->window, app); // the application quits when the window is closed

    /* Setup for toolbar button clicked callbacks */
    gui->open_button = GTK_BUTTON(gtk_builder_get_object(builder, "open_button"));
    g_signal_connect(G_OBJECT(gui->open_button), "clicked", G_CALLBACK(open_button_cb), gui);

    gui->connect_button = GTK_BUTTON(gtk_builder_get_object(builder, "connect_button"));
    g_signal_connect(G_OBJECT(gui->connect_button), "clicked", G_CALLBACK(connect_button_cb), gui);

    gui->disconnect_button = GTK_BUTTON(gtk_builder_get_object(builder, "disconnect_button"));
    g_signal_connect(G_OBJECT(gui->disconnect_button), "clicked", G_CALLBACK(disconnect_button_cb), gui);

    gui->flash_button = GTK_BUTTON(gtk_builder_get_object(builder, "flash_button"));
    g_signal_connect(G_OBJECT(gui->flash_button), "clicked", G_CALLBACK(flash_button_cb), gui);

    gui->reset_button = GTK_BUTTON(gtk_builder_get_object(builder, "reset_button"));
    g_signal_connect(G_OBJECT(gui->reset_button), "clicked", G_CALLBACK(reset_button_cb), gui);

    gui->export_button = GTK_BUTTON(gtk_builder_get_object(builder, "export_button"));
    g_signal_connect(G_OBJECT(gui->export_button), "clicked", G_CALLBACK(export_button_cb), gui);

    gui->erase_button = GTK_BUTTON(gtk_builder_get_object(builder, "erase_button"));
    g_signal_connect(G_OBJECT(gui->erase_button), "clicked", G_CALLBACK(erase_button_cb), gui);

    gui->devmem_treeview = GTK_TREE_VIEW(gtk_builder_get_object(builder, "devmem_treeview"));
    mem_view_init_headers(gui->devmem_treeview);
    devmem_store = gtk_list_store_new(5,
                                      G_TYPE_STRING,
                                      G_TYPE_STRING,
                                      G_TYPE_STRING,
                                      G_TYPE_STRING,
                                      G_TYPE_STRING);
    gtk_tree_view_set_model(gui->devmem_treeview, GTK_TREE_MODEL(devmem_store));
    g_object_unref(devmem_store);

    gui->filemem_treeview = GTK_TREE_VIEW(gtk_builder_get_object(builder, "filemem_treeview"));
    mem_view_init_headers(gui->filemem_treeview);
    filemem_store = gtk_list_store_new(5,
                                       G_TYPE_STRING,
                                       G_TYPE_STRING,
                                       G_TYPE_STRING,
                                       G_TYPE_STRING,
                                       G_TYPE_STRING);
    gtk_tree_view_set_model(gui->filemem_treeview, GTK_TREE_MODEL(filemem_store));
    g_object_unref(filemem_store);

    gui->core_id_label = GTK_LABEL(gtk_builder_get_object(builder, "core_id_value"));
    gui->chip_id_label = GTK_LABEL(gtk_builder_get_object(builder, "chip_id_value"));
    gui->flash_size_label = GTK_LABEL(gtk_builder_get_object(builder, "flash_size_value"));
    gui->ram_size_label = GTK_LABEL(gtk_builder_get_object(builder, "ram_size_value"));
    gui->device_frame = GTK_FRAME(gtk_builder_get_object(builder, "device_frame"));

    gui->notebook = GTK_NOTEBOOK(gtk_builder_get_object(builder, "mem_notebook"));
    g_signal_connect(gui->notebook, "switch-page", G_CALLBACK(notebook_switch_page_cb), gui);

    gui->devmem_box = GTK_BOX(gtk_builder_get_object(builder, "devmem_box"));

    gui->devmem_jmp_entry = GTK_ENTRY(gtk_builder_get_object(builder, "devmem_jmp_entry"));
    g_signal_connect(gui->devmem_jmp_entry, "activate", G_CALLBACK(devmem_jmp_cb), gui);

    gui->filemem_jmp_entry = GTK_ENTRY(gtk_builder_get_object(builder, "filemem_jmp_entry"));
    g_signal_connect(gui->filemem_jmp_entry, "activate", G_CALLBACK(filemem_jmp_cb), gui);
    gtk_editable_set_editable(GTK_EDITABLE(gui->filemem_jmp_entry), TRUE);

    gui->progress.bar = GTK_PROGRESS_BAR(gtk_builder_get_object(builder, "progressbar"));
    gtk_progress_bar_set_show_text(gui->progress.bar, TRUE);
    g_timeout_add(100, (GSourceFunc)progress_pulse_timeout, gui);

    gui->statusbar = GTK_STATUSBAR(gtk_builder_get_object(builder, "statusbar"));

    gui->infobar = GTK_INFO_BAR(gtk_builder_get_object(builder, "infobar"));
    gtk_info_bar_add_button(gui->infobar, "_OK", GTK_RESPONSE_OK);
    gui->infolabel = GTK_LABEL(gtk_label_new(""));
    gtk_info_bar_add_child(gui->infobar, GTK_WIDGET(gui->infolabel));
    g_signal_connect(gui->infobar, "response", G_CALLBACK(infobar_response_cb), NULL);

    /* Flash dialog (modal, the response is handled asynchronously) */
    gui->flash_dialog = GTK_DIALOG(gtk_builder_get_object(builder, "flash_dialog"));
    gtk_window_set_transient_for(GTK_WINDOW(gui->flash_dialog), gui->window);
    g_signal_connect(gui->flash_dialog, "response", G_CALLBACK(flash_dialog_response_cb), gui);
    gui->flash_dialog_entry = GTK_ENTRY(gtk_builder_get_object(builder, "flash_dialog_entry"));

    /* Erase dialog (modal, the response is handled asynchronously) */
    gui->erase_dialog = GTK_DIALOG(gtk_builder_get_object(builder, "erase_dialog"));
    gtk_window_set_transient_for(GTK_WINDOW(gui->erase_dialog), gui->window);
    g_signal_connect(gui->erase_dialog, "response", G_CALLBACK(erase_dialog_response_cb), gui);

    // widgets are visible by default in GTK4, the infobar and the progress bar are hidden in the UI file
    stlink_gui_set_disconnected(gui);
}

static void app_activate_cb(GtkApplication *app, gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);

    if(gui->window == NULL) {
        stlink_gui_build_ui(gui, app);
        stlink_gui_init_dnd(gui);
    }

    gtk_window_present(gui->window);
}

/* stlink-gui <file>: open the (last) file given on the command line at startup */
static void app_open_cb(GApplication *app, GFile **files, gint n_files, const gchar *hint, gpointer data) {
    STlinkGUI *gui = STLINK_GUI(data);
    gchar *path;
    (void)hint;

    app_activate_cb(GTK_APPLICATION(app), gui);

    if(n_files < 1) { return; }

    path = g_file_get_path(files[n_files - 1]);

    if(path != NULL && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
        stlink_gui_load_file(gui, path);
    } else {
        g_free(path);
    }
}

int32_t main(int32_t argc, char **argv) {
    STlinkGUI *gui;
    GtkApplication *app;
    int32_t status;

    /* Options handled before GTK takes over the command line */
    for(int32_t i = 1; i < argc; i++) {
        if(strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
            printf("v%s\n", STLINK_VERSION);
            return (EXIT_SUCCESS);
        } else if(strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            help();
            return (1);
        }
    }

    // stderr: messages about the chip description files, nothing about the ST-LINK
    stlink_log_set_level(UINFO);
    stlink_init_chipids(NULL);
    stlink_log_set_level(0);

    gui = g_object_new(STLINK_TYPE_GUI, NULL);

    // NON_UNIQUE: every invocation is an independent instance (as before with GTK3)
    app = gtk_application_new("org.stlink_org.stlink_gui",
                              G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(app_activate_cb), gui);
    g_signal_connect(app, "open", G_CALLBACK(app_open_cb), gui);

    status = g_application_run(G_APPLICATION(app), argc, argv);

    g_object_unref(app);
    g_object_unref(gui);
    return (status);
}
