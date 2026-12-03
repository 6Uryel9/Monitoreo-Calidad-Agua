"""
Ejecutar:   py -m streamlit run app.py
"""
import altair as alt
import mysql.connector
import pandas as pd
import streamlit as st

DB = {
    "host": "localhost",
    "user": "root",
    "password": "",              
    "database": "calidad_agua",
    "port": 3306,
}
GROQ_API_KEY = st.secrets.get("GROQ_API_KEY", "TU_API_KEY_DE_GROQ")   
MODELO_IA = "openai/gpt-oss-120b"        


VARIABLES = {
    "turbidez":    ("Turbidez",    "NTU", "#8c5a2b"),
    "humedad":     ("Humedad",     "%",   "#2e8b57"),
    "temperatura": ("Temperatura", "°C",  "#e07b00"),
}
LIMITE_TURBIDEZ = 4.0        # NOM-127-SSA1-2021 (NTU). 
REFRESCO = 10                

st.set_page_config(page_title="Calidad del agua", page_icon="💧", layout="wide")


@st.cache_data(ttl=REFRESCO, show_spinner=False)
def leer_todo(n: int) -> pd.DataFrame:
    con = mysql.connector.connect(**DB)
    try:
        cur = con.cursor()
        cur.execute(
            "SELECT fecha_hora, turbidez, humedad, temperatura "
            "FROM lecturas ORDER BY fecha_hora DESC LIMIT %s",
            (n,),
        )
        filas = cur.fetchall()
        cur.close()
    finally:
        con.close()
    df = pd.DataFrame(filas, columns=["fecha_hora", "turbidez", "humedad", "temperatura"])
    df["fecha_hora"] = pd.to_datetime(df["fecha_hora"])
    for c in VARIABLES:
        df[c] = pd.to_numeric(df[c], errors="coerce")
    return df.sort_values("fecha_hora").reset_index(drop=True)


def recomendaciones_ia(df: pd.DataFrame):
    from openai import OpenAI

    tabla = "\n".join(
        f"{f.fecha_hora:%d/%m/%Y %H:%M} | turbidez={f.turbidez} NTU | "
        f"humedad={f.humedad} % | temperatura={f.temperatura} °C"
        for f in df.tail(10).itertuples()
    )
    prompt = (
        "Eres un asistente de tratamiento de agua para un proyecto de IoT. "
        "Un ESP32 mide la turbidez del agua, y la temperatura y humedad del ambiente. "
        "Lecturas recientes:\n\n"
        f"{tabla}\n\n"
        f"Usa como referencia la NOM-127-SSA1-2021 (turbiedad máx. {LIMITE_TURBIDEZ} NTU).\n"
        "1. Indica en una frase si el agua parece aceptable o no.\n"
        "2. Señala tendencias o lecturas preocupantes.\n"
        "3. Da recomendaciones concretas y de bajo costo para mejorar la calidad del agua.\n"
        "Responde en español, en máximo 8 viñetas cortas. Aclara al final que es una "
        "orientación y que para consumo real se requiere un análisis de laboratorio."
    )
    cliente = OpenAI(api_key=GROQ_API_KEY, base_url="https://api.groq.com/openai/v1")
    respuesta = cliente.chat.completions.create(
        model=MODELO_IA,
        messages=[{"role": "user", "content": prompt}],
        max_tokens=800,
        stream=True,
    )
    for trozo in respuesta:
        texto = trozo.choices[0].delta.content if trozo.choices else None
        if texto:
            yield texto


def grafica(df: pd.DataFrame, nombre: str):
    titulo, unidad, color = VARIABLES[nombre]
    datos = df[["fecha_hora", nombre]].dropna()
    if datos.empty:
        st.info(f"Todavía no hay datos de {titulo.lower()}.")
        return
    base = alt.Chart(datos).encode(
        x=alt.X("fecha_hora:T", title="Fecha y hora"),
        y=alt.Y(f"{nombre}:Q", title=f"{titulo} ({unidad})"),
        tooltip=[alt.Tooltip("fecha_hora:T", title="Fecha", format="%d/%m %H:%M"),
                 alt.Tooltip(f"{nombre}:Q", title=titulo, format=".2f")],
    )
    capa = base.mark_line(color=color) + base.mark_circle(color=color, size=40)
    if nombre == "turbidez":
        capa += alt.Chart(pd.DataFrame({"y": [LIMITE_TURBIDEZ]})).mark_rule(
            color="red", strokeDash=[6, 4]).encode(y="y:Q")
    st.altair_chart(capa.properties(height=260), width="stretch")


st.title("💧 Monitoreo de calidad de agua")

with st.sidebar:
    n_lecturas = st.slider("Lecturas a mostrar", 10, 300, 60, step=10)
    auto = st.toggle("Actualizar automáticamente", value=True)


def obtener_df():
    try:
        return leer_todo(n_lecturas)
    except mysql.connector.Error as e:
        st.error(f"No se pudo leer MySQL: {e}")
        return None


tab_resumen, tab_graficas, tab_ia = st.tabs(["📊 Resumen", "📈 Gráficas", "🤖 Recomendaciones IA"])

with tab_resumen:
    @st.fragment(run_every=REFRESCO if auto else None)
    def resumen():
        df = obtener_df()
        if df is None:
            return
        if df.empty:
            st.warning("Aún no hay lecturas en la tabla `lecturas`.")
            return
        ultima = df.iloc[-1]
        for col, (nombre, (titulo, unidad, _)) in zip(st.columns(3), VARIABLES.items()):
            valor = ultima[nombre]
            col.metric(titulo, "—" if pd.isna(valor) else f"{valor:.2f} {unidad}")
        turb = ultima["turbidez"]
        if pd.isna(turb):
            st.info("Sin lectura de turbidez reciente.")
        elif turb <= LIMITE_TURBIDEZ:
            st.success(f"✅ Turbidez dentro del límite ({LIMITE_TURBIDEZ} NTU).")
        else:
            st.error(f"⚠️ Turbidez por encima del límite ({LIMITE_TURBIDEZ} NTU). Requiere tratamiento.")
        st.caption(f"Última lectura: {ultima['fecha_hora']:%d/%m/%Y %H:%M:%S}")

    resumen()

with tab_graficas:
    @st.fragment(run_every=REFRESCO if auto else None)
    def graficas():
        df = obtener_df()
        if df is None or df.empty:
            st.info("Sin datos todavía.")
            return
        for nombre in VARIABLES:
            st.subheader(VARIABLES[nombre][0])
            grafica(df, nombre)

    graficas()

with tab_ia:
    st.write("La IA analiza las últimas 10 lecturas y sugiere cómo mejorar el agua.")
    if st.button("Pedir recomendaciones", type="primary"):
        df = obtener_df()
        if df is None or df.empty:
            st.warning("No hay lecturas para analizar.")
        elif "TU_API_KEY" in GROQ_API_KEY:
            st.error("Falta tu API key de Groq en `.streamlit/secrets.toml`.")
        else:
            try:
                st.session_state["ia"] = st.write_stream(recomendaciones_ia(df))
            except Exception as e:
                st.error(f"Error al consultar la IA: {e}")
    elif "ia" in st.session_state:
        st.markdown(st.session_state["ia"])