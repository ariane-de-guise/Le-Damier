idf_component_register(
    SRCS "tableau_bord.c" "securite.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES partie esp_http_server esp_timer
    EMBED_FILES "web/index.html" "web/login.html" "web/app.js" "web/style.css"
)
