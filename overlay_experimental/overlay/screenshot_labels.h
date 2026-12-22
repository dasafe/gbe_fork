#pragma once

namespace screenshots {
struct Labels {
    const char *newest, *oldest, *favorites, *empty, *favorite, *unfavorite;
    const char *copy, *fit, *zoom_hint, *crop_hint, *pin_crop, *save_crop, *failed, *copied, *copy_failed;
    const char *delete_failed, *cleanup_failed, *settings_failed, *folder_failed;
};

inline const Labels &labels(int language)
{
    static constexpr Labels english{
        "Newest first", "Oldest first", "Favorites", "No favorites yet",
        "Add to favorites", "Remove from favorites", "Copy", "Fit",
        "Ctrl + mouse wheel to zoom at the pointer. Drag to pan.",
        "Drag to select an area.", "Pin crop", "Save crop",
        "Could not load or save the screenshot.", "Screenshot copied to the clipboard.",
        "Could not copy the screenshot.", "Some screenshots could not be deleted. Check the selection.",
        "Screenshot deleted. Some associated files could not be removed.",
        "Could not read or save the gallery settings.", "Could not open the screenshot folder."
    };
    static constexpr Labels spanish{
        u8"Más recientes primero", u8"Más antiguas primero", "Favoritas", u8"Todavía no hay favoritas",
        u8"Añadir a favoritas", "Quitar de favoritas", "Copiar", "Ajustar",
        u8"Ctrl + rueda para ampliar donde está el cursor. Arrastra para desplazarte.",
        u8"Arrastra para seleccionar un área.", "Fijar recorte", "Guardar recorte",
        "No se pudo cargar o guardar la captura.", "Captura copiada al portapapeles.",
        u8"No se pudo copiar la captura.", u8"No se pudieron eliminar algunas capturas. Revisa la selección.",
        u8"Se eliminó la captura. Quedan archivos asociados que no se pudieron eliminar.",
        u8"No se pudieron leer o guardar los ajustes de la galería.", "No se pudo abrir la carpeta de capturas."
    };
    return language == 22 || language == 23 ? spanish : english;
}
} // namespace screenshots
